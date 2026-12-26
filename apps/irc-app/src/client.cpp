#include <irc/app/client.hpp>

#include <array>
#include <asio.hpp>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <irc/proto/message.hpp>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace irc::app {

namespace {

constexpr std::size_t readChunkSize = 4096;

using WorkGuard = asio::executor_work_guard<asio::io_context::executor_type>;

bool isValidIdentity(const irc::core::Identity &identity) {
    return !identity.nick.empty() && !identity.user.empty() && !identity.realName.empty();
}

bool isValidConfig(const ConnectConfig &config) {
    return !config.host.empty() && config.port > 0 && isValidIdentity(/*identity=*/config.identity);
}

std::optional<asio::ip::tcp::socket> connectTcpSocket(asio::io_context &ioContext,
                                                      const std::string &host, std::uint16_t port) {
    asio::error_code error;
    asio::ip::tcp::resolver resolver(ioContext);
    const auto endpoints = resolver.resolve(host, std::to_string(port), error);
    if (error) {
        return std::nullopt;
    }
    asio::ip::tcp::socket socket(ioContext);
    asio::connect(socket, endpoints, error);
    if (error) {
        return std::nullopt;
    }
    return socket;
}

}

struct IrcClient::Impl {
    Impl() = default;

    ~Impl() { disconnect(); }

    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;
    Impl(Impl &&) = delete;
    Impl &operator=(Impl &&) = delete;

    [[nodiscard]] std::expected<void, ConnectError> connect(ConnectConfig config) {
        if (!isValidConfig(config)) {
            return std::unexpected(ConnectError::InvalidConfig);
        }
        std::lock_guard lifecycleLock(lifecycleMutex_);
        disconnectLocked();
        resetTransportState();
        publishState(/*nextState=*/irc::core::ConnectionState::Connecting);

        auto socket = connectTcpSocket(ioContext_, /*host=*/config.host, /*port=*/config.port);
        if (!socket.has_value()) {
            publishState(/*nextState=*/irc::core::ConnectionState::Disconnected);
            return std::unexpected(ConnectError::ConnectFailed);
        }

        startSession(/*socket=*/std::move(*socket), /*identity=*/std::move(config.identity));
        return {};
    }

    void disconnect() {
        std::lock_guard lifecycleLock(lifecycleMutex_);
        disconnectLocked();
    }

    [[nodiscard]] irc::core::ConnectionState state() const {
        std::lock_guard lock(mutex_);
        return state_;
    }

    [[nodiscard]] bool waitForState(irc::core::ConnectionState target,
                                    std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return stateCv_.wait_for(lock, timeout, [this, target]() { return state_ == target; });
    }

  private:
    void disconnectLocked() {
        {
            std::lock_guard lock(mutex_);
            if (stopped_) {
                return;
            }
            stopped_ = true;
        }

        asio::post(ioContext_, [this]() { shutdownOnIoThread(); });

        if (worker_.joinable()) {
            worker_.join();
        }

        publishState(/*nextState=*/irc::core::ConnectionState::Disconnected);
    }

    void resetTransportState() {
        ioContext_.restart();
        socket_.reset();
        workGuard_.reset();
        session_.reset();
        readBuffer_.clear();
        outboundQueue_.clear();
        writeInFlight_ = false;
        closing_ = false;
    }

    void startSession(asio::ip::tcp::socket socket, irc::core::Identity identity) {
        socket_.emplace(std::move(socket));
        session_.emplace(std::move(identity));
        workGuard_.emplace(asio::make_work_guard(ioContext_));

        {
            std::lock_guard lock(mutex_);
            stopped_ = false;
        }

        const auto handshake = session_->onConnected();
        publishState(/*nextState=*/session_->state());
        enqueueMessages(handshake);
        startRead();

        worker_ = std::thread([this]() { ioContext_.run(); });
    }

    void publishState(irc::core::ConnectionState nextState) {
        {
            std::lock_guard lock(mutex_);
            state_ = nextState;
        }
        stateCv_.notify_all();
    }

    [[nodiscard]] bool canSend() const {
        return !closing_ && !writeInFlight_ && !outboundQueue_.empty();
    }

    void enqueueMessages(const std::vector<irc::proto::Message> &messages) {
        if (closing_ || messages.empty()) {
            return;
        }
        for (const auto &message : messages) {
            if (auto wire = irc::proto::serializeMessage(message)) {
                outboundQueue_.push_back(std::move(*wire));
            }
        }
        drainOutbound();
    }

    void drainOutbound() {
        if (!canSend() || !socket_.has_value() || !socket_->is_open()) {
            return;
        }
        writeInFlight_ = true;
        const std::string &payload = outboundQueue_.front();
        asio::async_write(
            *socket_, asio::buffer(payload.data(), payload.size()),
            [this](const asio::error_code &error, std::size_t) { onWriteComplete(error); });
    }

    void onWriteComplete(const asio::error_code &error) {
        writeInFlight_ = false;
        if (!outboundQueue_.empty()) {
            outboundQueue_.pop_front();
        }
        if (closing_) {
            return;
        }
        if (error) {
            handleTransportClosed();
            return;
        }
        drainOutbound();
    }

    void startRead() {
        if (closing_ || !socket_.has_value() || !socket_->is_open()) {
            return;
        }
        socket_->async_read_some(asio::buffer(readChunk_), [this](const asio::error_code &error,
                                                                  std::size_t bytesTransferred) {
            onReadComplete(error, bytesTransferred);
        });
    }

    void onReadComplete(const asio::error_code &error, std::size_t bytesTransferred) {
        if (closing_) {
            return;
        }
        if (bytesTransferred > 0) {
            consumeReadBytes(bytesTransferred);
        }
        if (error) {
            handleTransportClosed();
            return;
        }
        startRead();
    }

    void consumeReadBytes(std::size_t bytesTransferred) {
        readBuffer_.append(readChunk_.data(), bytesTransferred);
        std::size_t start = 0;
        for (std::size_t newlinePos = readBuffer_.find('\n'); newlinePos != std::string::npos;
             newlinePos = readBuffer_.find('\n', start)) {
            std::string_view line(readBuffer_.data() + start, newlinePos - start);
            if (line.ends_with('\r')) {
                line.remove_suffix(1);
            }
            handleIncomingLine(line);
            start = newlinePos + 1;
        }
        if (start > 0) {
            readBuffer_.erase(0, start);
        }
    }

    void handleIncomingLine(std::string_view line) {
        if (!session_.has_value()) {
            return;
        }
        const auto parsed = irc::proto::parseMessage(line);
        if (!parsed.has_value()) {
            return;
        }
        const auto previousState = session_->state();
        const auto replies = session_->onMessage(*parsed);
        if (session_->state() != previousState) {
            publishState(/*nextState=*/session_->state());
        }
        enqueueMessages(replies);
    }

    void handleTransportClosed() {
        closeSocket();
        if (!writeInFlight_) {
            outboundQueue_.clear();
        }
        if (session_.has_value()) {
            session_->onDisconnected();
        }
        publishState(/*nextState=*/irc::core::ConnectionState::Disconnected);
    }

    void closeSocket() {
        if (!socket_.has_value() || !socket_->is_open()) {
            return;
        }
        asio::error_code ignore;
        socket_->shutdown(asio::ip::tcp::socket::shutdown_both, ignore);
        socket_->close(ignore);
    }

    void shutdownOnIoThread() {
        closing_ = true;
        closeSocket();
        if (session_.has_value()) {
            session_->onDisconnected();
        }
        workGuard_.reset();
    }

    std::mutex lifecycleMutex_;
    mutable std::mutex mutex_;
    mutable std::condition_variable stateCv_;
    irc::core::ConnectionState state_ = irc::core::ConnectionState::Disconnected;
    bool stopped_ = true;

    std::optional<irc::core::Session> session_;
    std::array<char, readChunkSize> readChunk_{};
    std::string readBuffer_;
    std::deque<std::string> outboundQueue_;
    bool writeInFlight_ = false;
    bool closing_ = false;

    asio::io_context ioContext_;
    std::optional<WorkGuard> workGuard_;
    std::optional<asio::ip::tcp::socket> socket_;
    std::thread worker_;
};

IrcClient::IrcClient() : impl_(std::make_unique<Impl>()) {}

IrcClient::~IrcClient() { disconnect(); }

std::expected<void, ConnectError> IrcClient::connect(ConnectConfig config) {
    return impl_->connect(/*config=*/std::move(config));
}

void IrcClient::disconnect() { impl_->disconnect(); }

irc::core::ConnectionState IrcClient::state() const { return impl_->state(); }

bool IrcClient::waitForState(irc::core::ConnectionState target,
                             std::chrono::milliseconds timeout) const {
    return impl_->waitForState(target, timeout);
}

}
