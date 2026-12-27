#include <irc/app/client.hpp>

#include <algorithm>
#include <array>
#include <asio.hpp>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <future>
#include <irc/proto/message.hpp>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace irc::app {

namespace {

constexpr std::size_t readChunkSize = 4096;

using WorkGuard = asio::executor_work_guard<asio::io_context::executor_type>;
using CommandResult = std::expected<void, irc::core::CommandError>;
using ActionStatus = std::expected<void, irc::core::ActionError>;

bool isValidIdentity(const irc::core::Identity &identity) {
    return !identity.nick.empty() && !identity.user.empty() && !identity.realName.empty();
}

bool isValidConfig(const ConnectConfig &config) {
    return !config.host.empty() && config.port > 0 && isValidIdentity(config.identity);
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

irc::core::WindowInfo defaultStatusWindow() { return irc::core::WindowInfo{1, "status", false}; }

std::vector<std::string> formatChannelNicks(const std::vector<irc::core::ChannelMember> &members) {
    std::vector<std::string> nicks;
    nicks.reserve(members.size());
    for (const auto &member : members) {
        nicks.push_back(irc::core::formatMember(member));
    }
    return nicks;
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
        publishState(irc::core::ConnectionState::Connecting);

        auto socket = connectTcpSocket(ioContext_, config.host, config.port);
        if (!socket.has_value()) {
            publishState(irc::core::ConnectionState::Disconnected);
            return std::unexpected(ConnectError::ConnectFailed);
        }

        startSession(std::move(*socket), std::move(config.identity));
        return {};
    }

    void disconnect() {
        std::lock_guard lifecycleLock(lifecycleMutex_);
        disconnectLocked();
    }

    [[nodiscard]] CommandResult join(std::string_view channel) {
        std::string channelCopy(channel);
        return dispatchCommand([channelCopy = std::move(channelCopy)](irc::core::Session &session) {
            return session.join(channelCopy);
        });
    }

    [[nodiscard]] CommandResult sendPrivmsg(std::string_view target, std::string_view text) {
        std::string targetCopy(target);
        std::string textCopy(text);
        return dispatchCommand([targetCopy = std::move(targetCopy),
                                textCopy = std::move(textCopy)](irc::core::Session &session) {
            return session.sendPrivmsg(targetCopy, textCopy);
        });
    }

    [[nodiscard]] ActionStatus executeInput(std::string_view input) {
        std::lock_guard lifecycleLock(lifecycleMutex_);
        if (isStopped()) {
            return std::unexpected(irc::core::ActionError::NotRegistered);
        }

        auto promise = std::make_shared<std::promise<ActionStatus>>();
        auto future = promise->get_future();
        std::string inputCopy(input);
        asio::post(ioContext_, [this, promise, inputCopy = std::move(inputCopy)]() {
            promise->set_value(executeInputOnIoThread(inputCopy));
        });
        return future.get();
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

    [[nodiscard]] std::vector<std::string> channels() const {
        std::lock_guard lock(mutex_);
        return channels_;
    }

    [[nodiscard]] std::optional<irc::core::ChannelState>
    channelState(std::string_view channel) const {
        const std::string key = irc::core::toAsciiLower(channel);
        std::lock_guard lock(mutex_);
        const auto found = channelStates_.find(key);
        if (found == channelStates_.end()) {
            return std::nullopt;
        }
        return found->second;
    }

    [[nodiscard]] std::vector<irc::core::WindowInfo> windows() const {
        std::lock_guard lock(mutex_);
        return windows_;
    }

    [[nodiscard]] irc::core::WindowInfo activeWindow() const {
        std::lock_guard lock(mutex_);
        return activeWindow_;
    }

    [[nodiscard]] irc::tui::ViewState viewState(std::string_view clockText,
                                                std::string_view inputText) const {
        std::lock_guard lock(mutex_);
        const std::string targetKey = irc::core::toAsciiLower(activeWindow_.target);
        std::vector<irc::core::BufferEntry> entries;
        if (const auto found = buffers_.find(targetKey); found != buffers_.end()) {
            entries = found->second.entries();
        }
        std::string topic;
        std::string channelModes;
        std::vector<std::string> nicks;
        if (const auto found = channelStates_.find(targetKey); found != channelStates_.end()) {
            topic = found->second.topic;
            channelModes = found->second.modes;
            nicks = formatChannelNicks(found->second.members);
        }
        return irc::tui::ViewState{
            std::string(clockText),
            nick_,
            activeWindow_.number,
            activeWindow_.target,
            serverName_,
            state_,
            std::move(entries),
            std::string(inputText),
            std::move(topic),
            std::move(channelModes),
            std::move(nicks),
        };
    }

    [[nodiscard]] std::vector<irc::core::BufferEntry> bufferEntries(std::string_view target) const {
        const std::string key = irc::core::toAsciiLower(target);
        std::lock_guard lock(mutex_);
        const auto found = buffers_.find(key);
        if (found == buffers_.end()) {
            return {};
        }
        return found->second.entries();
    }

    [[nodiscard]] std::vector<std::string> bufferLines(std::string_view target) const {
        const std::string key = irc::core::toAsciiLower(target);
        std::lock_guard lock(mutex_);
        const auto found = buffers_.find(key);
        if (found == buffers_.end()) {
            return {};
        }
        return found->second.formattedLines();
    }

    [[nodiscard]] bool waitForJoined(std::string_view channel,
                                     std::chrono::milliseconds timeout) const {
        const std::string key = irc::core::toAsciiLower(channel);
        std::unique_lock lock(mutex_);
        return stateCv_.wait_for(lock, timeout, [this, &key]() {
            return std::ranges::any_of(channels_, [&key](const std::string &joined) {
                return irc::core::toAsciiLower(joined) == key;
            });
        });
    }

    [[nodiscard]] bool waitForActiveTarget(std::string_view target,
                                           std::chrono::milliseconds timeout) const {
        const std::string key = irc::core::toAsciiLower(target);
        std::unique_lock lock(mutex_);
        return stateCv_.wait_for(lock, timeout, [this, &key]() {
            return irc::core::toAsciiLower(activeWindow_.target) == key;
        });
    }

    [[nodiscard]] bool waitForBufferCount(std::string_view target, std::size_t count,
                                          std::chrono::milliseconds timeout) const {
        const std::string key = irc::core::toAsciiLower(target);
        std::unique_lock lock(mutex_);
        return stateCv_.wait_for(lock, timeout, [this, &key, count]() {
            const auto found = buffers_.find(key);
            const std::size_t current =
                found == buffers_.end() ? 0 : found->second.entries().size();
            return current >= count;
        });
    }

  private:
    template <typename Fn> [[nodiscard]] CommandResult dispatchCommand(Fn &&command) {
        std::lock_guard lifecycleLock(lifecycleMutex_);
        if (isStopped()) {
            return std::unexpected(irc::core::CommandError::NotRegistered);
        }

        auto promise = std::make_shared<std::promise<CommandResult>>();
        auto future = promise->get_future();
        asio::post(ioContext_, [this, promise, action = std::forward<Fn>(command)]() mutable {
            promise->set_value(executeCommandOnIoThread(action));
        });
        return future.get();
    }

    [[nodiscard]] bool canExecuteSessionAction() const {
        return !closing_ && !disconnectAfterFlush_ && session_.has_value();
    }

    template <typename Fn> [[nodiscard]] CommandResult executeCommandOnIoThread(Fn &command) {
        if (!canExecuteSessionAction()) {
            return std::unexpected(irc::core::CommandError::NotRegistered);
        }
        const auto message = command(*session_);
        if (!message.has_value()) {
            return std::unexpected(message.error());
        }
        enqueueMessages({*message});
        publishSnapshot();
        return {};
    }

    [[nodiscard]] ActionStatus executeInputOnIoThread(std::string_view input) {
        if (!canExecuteSessionAction()) {
            return std::unexpected(irc::core::ActionError::NotRegistered);
        }
        const auto result = session_->executeInput(input);
        if (!result.has_value()) {
            return std::unexpected(result.error());
        }
        enqueueMessages(result->outbound);
        publishSnapshot();
        finishQuitIfRequested(result->quitRequested);
        return {};
    }

    void finishQuitIfRequested(bool quitRequested) {
        if (!quitRequested) {
            return;
        }
        disconnectAfterFlush_ = true;
        if (!writeInFlight_) {
            handleTransportClosed();
        }
    }

    [[nodiscard]] bool isStopped() const {
        std::lock_guard lock(mutex_);
        return stopped_;
    }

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

        publishSnapshot();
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
        disconnectAfterFlush_ = false;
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
        publishSnapshot();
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

    void publishSnapshot() {
        if (!session_.has_value()) {
            publishState(irc::core::ConnectionState::Disconnected);
            return;
        }
        {
            std::lock_guard lock(mutex_);
            state_ = session_->state();
            nick_ = session_->identity().nick;
            serverName_ = session_->serverName();
            channels_ = session_->channels();
            channelStates_ = session_->channelStates();
            windows_ = session_->windows();
            activeWindow_ = session_->activeWindow();
            buffers_ = session_->buffers();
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

    [[nodiscard]] bool shouldCloseAfterWrite(const asio::error_code &error) const {
        return static_cast<bool>(error) || (disconnectAfterFlush_ && outboundQueue_.empty());
    }

    void onWriteComplete(const asio::error_code &error) {
        writeInFlight_ = false;
        if (!outboundQueue_.empty()) {
            outboundQueue_.pop_front();
        }
        if (closing_) {
            return;
        }
        if (shouldCloseAfterWrite(error)) {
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
        const auto replies = session_->onMessage(*parsed);
        publishSnapshot();
        if (!disconnectAfterFlush_) {
            enqueueMessages(replies);
        }
    }

    void handleTransportClosed() {
        disconnectAfterFlush_ = false;
        closeSocket();
        if (!writeInFlight_) {
            outboundQueue_.clear();
        }
        if (session_.has_value()) {
            session_->onDisconnected();
        }
        publishSnapshot();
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
        disconnectAfterFlush_ = false;
        closeSocket();
        if (session_.has_value()) {
            session_->onDisconnected();
        }
        publishSnapshot();
        workGuard_.reset();
    }

    std::mutex lifecycleMutex_;
    mutable std::mutex mutex_;
    mutable std::condition_variable stateCv_;
    irc::core::ConnectionState state_ = irc::core::ConnectionState::Disconnected;
    std::string nick_;
    std::string serverName_;
    std::vector<std::string> channels_;
    std::map<std::string, irc::core::ChannelState> channelStates_;
    std::vector<irc::core::WindowInfo> windows_{defaultStatusWindow()};
    irc::core::WindowInfo activeWindow_ = defaultStatusWindow();
    std::map<std::string, irc::core::TextBuffer> buffers_;
    bool stopped_ = true;

    std::optional<irc::core::Session> session_;
    std::array<char, readChunkSize> readChunk_{};
    std::string readBuffer_;
    std::deque<std::string> outboundQueue_;
    bool writeInFlight_ = false;
    bool closing_ = false;
    bool disconnectAfterFlush_ = false;

    asio::io_context ioContext_;
    std::optional<WorkGuard> workGuard_;
    std::optional<asio::ip::tcp::socket> socket_;
    std::thread worker_;
};

IrcClient::IrcClient() : impl_(std::make_unique<Impl>()) {}

IrcClient::~IrcClient() { disconnect(); }

std::expected<void, ConnectError> IrcClient::connect(ConnectConfig config) {
    return impl_->connect(std::move(config));
}

void IrcClient::disconnect() { impl_->disconnect(); }

std::expected<void, irc::core::CommandError> IrcClient::join(std::string_view channel) {
    return impl_->join(channel);
}

std::expected<void, irc::core::CommandError> IrcClient::sendPrivmsg(std::string_view target,
                                                                    std::string_view text) {
    return impl_->sendPrivmsg(target, text);
}

std::expected<void, irc::core::ActionError> IrcClient::executeInput(std::string_view input) {
    return impl_->executeInput(input);
}

irc::core::ConnectionState IrcClient::state() const { return impl_->state(); }

bool IrcClient::waitForState(irc::core::ConnectionState target,
                             std::chrono::milliseconds timeout) const {
    return impl_->waitForState(target, timeout);
}

std::vector<std::string> IrcClient::channels() const { return impl_->channels(); }

std::optional<irc::core::ChannelState> IrcClient::channelState(std::string_view channel) const {
    return impl_->channelState(channel);
}

std::vector<irc::core::WindowInfo> IrcClient::windows() const { return impl_->windows(); }

irc::core::WindowInfo IrcClient::activeWindow() const { return impl_->activeWindow(); }

irc::tui::ViewState IrcClient::viewState(std::string_view clockText,
                                         std::string_view inputText) const {
    return impl_->viewState(clockText, inputText);
}

std::vector<irc::core::BufferEntry> IrcClient::bufferEntries(std::string_view target) const {
    return impl_->bufferEntries(target);
}

std::vector<std::string> IrcClient::bufferLines(std::string_view target) const {
    return impl_->bufferLines(target);
}

bool IrcClient::waitForJoined(std::string_view channel, std::chrono::milliseconds timeout) const {
    return impl_->waitForJoined(channel, timeout);
}

bool IrcClient::waitForActiveTarget(std::string_view target,
                                    std::chrono::milliseconds timeout) const {
    return impl_->waitForActiveTarget(target, timeout);
}

bool IrcClient::waitForBufferCount(std::string_view target, std::size_t count,
                                   std::chrono::milliseconds timeout) const {
    return impl_->waitForBufferCount(target, count, timeout);
}

}
