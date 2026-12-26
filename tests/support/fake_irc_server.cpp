#include <fake_irc_server.hpp>

#include <array>
#include <asio.hpp>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace jak::test {

namespace {

constexpr std::string_view loopbackHost = "127.0.0.1";
constexpr std::size_t readChunkSize = 4096;

struct CloseSocket {};

using OutboundOp = std::variant<std::string, CloseSocket>;
using WorkGuard = asio::executor_work_guard<asio::io_context::executor_type>;

std::string normalizeLine(std::string_view line) {
    if (line.ends_with("\r\n")) {
        line.remove_suffix(2);
    } else if (line.ends_with('\n')) {
        line.remove_suffix(1);
    }
    std::string out;
    out.reserve(line.size() + 2);
    out.append(line);
    out.append("\r\n");
    return out;
}

std::string toAsciiUpper(std::string_view text) {
    std::string upper;
    upper.reserve(text.size());
    for (const char chr : text) {
        const bool isLower = chr >= 'a' && chr <= 'z';
        upper.push_back(isLower ? static_cast<char>(chr - 'a' + 'A') : chr);
    }
    return upper;
}

}

struct FakeIrcServer::Impl {
    explicit Impl(std::vector<ScriptStep> script)
        : scriptDone_(script.empty()), script_(std::move(script)),
          workGuard_(asio::make_work_guard(io_)), acceptor_(io_) {
        const asio::ip::tcp::endpoint endpoint(asio::ip::address_v4::loopback(), 0);
        acceptor_.open(endpoint.protocol());
        acceptor_.set_option(asio::ip::tcp::acceptor::reuse_address(true));
        acceptor_.bind(endpoint);
        acceptor_.listen();
        port_ = static_cast<std::uint16_t>(acceptor_.local_endpoint().port());

        startAccept();
        worker_ = std::thread([this]() { io_.run(); });
    }

    ~Impl() { stop(); }

    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;
    Impl(Impl &&) = delete;
    Impl &operator=(Impl &&) = delete;

    [[nodiscard]] std::uint16_t port() const { return port_; }

    void sendLine(std::string_view line) {
        {
            std::lock_guard lock(mutex_);
            if (stopped_) {
                return;
            }
        }
        std::string payload = normalizeLine(line);
        asio::post(io_, [this, payload = std::move(payload)]() mutable {
            enqueueOutbound(/*op=*/std::move(payload));
        });
    }

    [[nodiscard]] std::vector<std::string> receivedLines() const {
        std::lock_guard lock(mutex_);
        return receivedLines_;
    }

    [[nodiscard]] bool waitForConnected(std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [this]() { return connected_ || stopped_; }) &&
               connected_;
    }

    [[nodiscard]] bool waitForReceivedCount(std::size_t count,
                                            std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [this, count]() {
            return receivedLines_.size() >= count || stopped_;
        }) && receivedLines_.size() >= count;
    }

    [[nodiscard]] bool waitForScriptDone(std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [this]() { return scriptDone_ || stopped_; }) &&
               scriptDone_;
    }

    void stop() {
        {
            std::lock_guard lock(mutex_);
            if (stopped_) {
                return;
            }
            stopped_ = true;
        }
        cv_.notify_all();

        asio::post(io_, [this]() { shutdownOnIoThread(); });

        if (worker_.joinable()) {
            worker_.join();
        }
    }

  private:
    void startAccept() {
        acceptor_.async_accept([this](const asio::error_code &ec, asio::ip::tcp::socket peer) {
            onAccept(ec, /*peer=*/std::move(peer));
        });
    }

    void onAccept(const asio::error_code &ec, asio::ip::tcp::socket peer) {
        if (closing_ || ec) {
            return;
        }
        socket_.emplace(std::move(peer));
        {
            std::lock_guard lock(mutex_);
            connected_ = true;
        }
        cv_.notify_all();
        drainOutbound();
        advanceScript();
        startRead();
    }

    [[nodiscard]] bool hasOpenSocket() const { return socket_.has_value() && socket_->is_open(); }

    [[nodiscard]] bool canDrainOutbound() const {
        return !closing_ && !writeInFlight_ && hasOpenSocket();
    }

    [[nodiscard]] bool isScriptComplete() const {
        return scriptIndex_ >= script_.size() && outboundQueue_.empty() && !writeInFlight_;
    }

    void startRead() {
        if (closing_ || !hasOpenSocket()) {
            return;
        }
        socket_->async_read_some(asio::buffer(readChunk_),
                                 [this](const asio::error_code &ec, std::size_t bytesTransferred) {
                                     onReadComplete(ec, bytesTransferred);
                                 });
    }

    void onReadComplete(const asio::error_code &ec, std::size_t bytesTransferred) {
        if (closing_) {
            return;
        }
        if (bytesTransferred > 0) {
            consumeReadBytes(bytesTransferred);
        }
        if (ec) {
            closeClientSocket();
            return;
        }
        startRead();
    }

    void consumeReadBytes(std::size_t bytesTransferred) {
        readBuffer_.append(readChunk_.data(), bytesTransferred);
        while (true) {
            const std::size_t newlinePos = readBuffer_.find('\n');
            if (newlinePos == std::string::npos) {
                break;
            }
            std::string line = readBuffer_.substr(0, newlinePos);
            readBuffer_.erase(0, newlinePos + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            handleIncomingLine(/*line=*/std::move(line));
        }
    }

    void handleIncomingLine(std::string line) {
        const bool matched = matchesCurrentExpectation(line);
        {
            std::lock_guard lock(mutex_);
            receivedLines_.push_back(std::move(line));
        }
        cv_.notify_all();
        if (matched) {
            ++scriptIndex_;
            advanceScript();
        }
    }

    [[nodiscard]] bool matchesCurrentExpectation(std::string_view line) const {
        if (scriptIndex_ >= script_.size()) {
            return false;
        }
        const auto *expected = std::get_if<ExpectCommand>(&script_[scriptIndex_]);
        if (expected == nullptr) {
            return false;
        }
        const auto parsed = irc::proto::parseMessage(line);
        return parsed.has_value() && parsed->command == toAsciiUpper(/*text=*/expected->command);
    }

    void advanceScript() {
        while (scriptIndex_ < script_.size()) {
            if (std::holds_alternative<ExpectCommand>(script_[scriptIndex_])) {
                break;
            }
            const ScriptStep &step = script_[scriptIndex_];
            ++scriptIndex_;
            executeOutboundStep(step);
        }
        updateScriptDone();
    }

    void executeOutboundStep(const ScriptStep &step) {
        if (const auto *sendLineStep = std::get_if<SendLine>(&step)) {
            enqueueOutbound(/*op=*/normalizeLine(/*line=*/sendLineStep->line));
        } else if (const auto *sendRawStep = std::get_if<SendRaw>(&step)) {
            enqueueOutbound(/*op=*/sendRawStep->bytes);
        } else if (std::holds_alternative<CloseConnection>(step)) {
            enqueueOutbound(/*op=*/CloseSocket{});
        }
    }

    void enqueueOutbound(OutboundOp op) {
        if (closing_) {
            return;
        }
        outboundQueue_.push_back(std::move(op));
        drainOutbound();
    }

    void drainOutbound() {
        if (!canDrainOutbound()) {
            return;
        }
        if (outboundQueue_.empty()) {
            updateScriptDone();
            return;
        }
        if (std::holds_alternative<CloseSocket>(outboundQueue_.front())) {
            outboundQueue_.pop_front();
            closeClientSocket();
            updateScriptDone();
            return;
        }
        startWriteFront();
    }

    void startWriteFront() {
        const auto &payload = std::get<std::string>(outboundQueue_.front());
        writeInFlight_ = true;
        asio::async_write(*socket_, asio::buffer(payload.data(), payload.size()),
                          [this](const asio::error_code &ec, std::size_t) { onWriteComplete(ec); });
    }

    void onWriteComplete(const asio::error_code &ec) {
        writeInFlight_ = false;
        if (!outboundQueue_.empty()) {
            outboundQueue_.pop_front();
        }
        if (closing_ || ec) {
            return;
        }
        drainOutbound();
    }

    void updateScriptDone() {
        if (!isScriptComplete()) {
            return;
        }
        {
            std::lock_guard lock(mutex_);
            if (scriptDone_) {
                return;
            }
            scriptDone_ = true;
        }
        cv_.notify_all();
    }

    void closeAcceptor() {
        if (acceptor_.is_open()) {
            asio::error_code ignore;
            acceptor_.close(ignore);
        }
    }

    void closeClientSocket() {
        if (hasOpenSocket()) {
            asio::error_code ignore;
            socket_->shutdown(asio::ip::tcp::socket::shutdown_both, ignore);
            socket_->close(ignore);
        }
    }

    void shutdownOnIoThread() {
        closing_ = true;
        closeAcceptor();
        closeClientSocket();
        outboundQueue_.clear();
        workGuard_.reset();
        io_.stop();
    }

    mutable std::mutex mutex_;
    mutable std::condition_variable cv_;
    std::vector<std::string> receivedLines_;
    bool connected_ = false;
    bool scriptDone_ = false;
    bool stopped_ = false;

    std::uint16_t port_ = 0;
    std::vector<ScriptStep> script_;
    std::size_t scriptIndex_ = 0;
    std::array<char, readChunkSize> readChunk_{};
    std::string readBuffer_;
    std::deque<OutboundOp> outboundQueue_;
    bool writeInFlight_ = false;
    bool closing_ = false;

    asio::io_context io_;
    std::optional<WorkGuard> workGuard_;
    asio::ip::tcp::acceptor acceptor_;
    std::optional<asio::ip::tcp::socket> socket_;
    std::thread worker_;
};

FakeIrcServer::FakeIrcServer(std::vector<ScriptStep> script)
    : impl_(std::make_unique<Impl>(std::move(script))) {}

FakeIrcServer::~FakeIrcServer() { stop(); }

std::string FakeIrcServer::host() const { return std::string(loopbackHost); }

std::uint16_t FakeIrcServer::port() const { return impl_->port(); }

void FakeIrcServer::sendLine(std::string_view line) { impl_->sendLine(line); }

std::vector<std::string> FakeIrcServer::receivedLines() const { return impl_->receivedLines(); }

std::vector<irc::proto::Message> FakeIrcServer::receivedMessages() const {
    const auto lines = receivedLines();
    std::vector<irc::proto::Message> messages;
    messages.reserve(lines.size());
    for (const auto &line : lines) {
        if (auto parsed = irc::proto::parseMessage(line)) {
            messages.push_back(std::move(*parsed));
        }
    }
    return messages;
}

bool FakeIrcServer::waitForConnected(std::chrono::milliseconds timeout) const {
    return impl_->waitForConnected(timeout);
}

bool FakeIrcServer::waitForReceivedCount(std::size_t count,
                                         std::chrono::milliseconds timeout) const {
    return impl_->waitForReceivedCount(count, timeout);
}

bool FakeIrcServer::waitForScriptDone(std::chrono::milliseconds timeout) const {
    return impl_->waitForScriptDone(timeout);
}

void FakeIrcServer::stop() { impl_->stop(); }

}
