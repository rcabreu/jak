#include <irc/app/client.hpp>

#include <algorithm>
#include <array>
#include <asio.hpp>
#include <asio/ssl.hpp>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <future>
#include <irc/proto/message.hpp>
#include <map>
#include <memory>
#include <mutex>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <openssl/ssl.h>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace irc::app {

namespace {

constexpr std::size_t readChunkSize = 4096;
constexpr std::uint16_t defaultPlainPort = 6667;
constexpr std::uint16_t defaultTlsPort = 6697;

using WorkGuard = asio::executor_work_guard<asio::io_context::executor_type>;
using TcpSocket = asio::ip::tcp::socket;
using TlsStream = asio::ssl::stream<TcpSocket>;
using TransportStream = std::variant<TcpSocket, TlsStream>;
using CommandResult = std::expected<void, irc::core::CommandError>;
using ActionStatus = std::expected<void, irc::core::ActionError>;

bool isValidIdentity(const irc::core::Identity &identity) {
    return !identity.nick.empty() && !identity.user.empty() && !identity.realName.empty();
}

bool isValidSasl(const std::optional<irc::core::SaslCredentials> &sasl) {
    return !sasl.has_value() || (!sasl->username.empty() && !sasl->password.empty());
}

bool isValidConfig(const ConnectConfig &config) {
    return !config.host.empty() && config.port > 0 && isValidIdentity(config.identity) &&
           isValidSasl(config.sasl) && config.mentionDuration > std::chrono::milliseconds::zero() &&
           config.keepalive.valid();
}

bool configureTrustStore(asio::ssl::context &context, const TlsConfig &tls) {
    asio::error_code error;
    if (!tls.caCertPem.empty()) {
        context.add_certificate_authority(asio::buffer(tls.caCertPem.data(), tls.caCertPem.size()),
                                          error);
        return !error;
    }
    if (!tls.caCertFile.empty()) {
        context.load_verify_file(tls.caCertFile, error);
        return !error;
    }
    if (tls.verifyPeer) {
        context.set_default_verify_paths(error);
        return !error;
    }
    return true;
}

std::expected<asio::ssl::context, ConnectError> buildTlsContext(const TlsConfig &tls) {
    asio::ssl::context context(asio::ssl::context::tls_client);
    asio::error_code error;
    context.set_options(asio::ssl::context::default_workarounds | asio::ssl::context::no_sslv2 |
                            asio::ssl::context::no_sslv3 | asio::ssl::context::no_tlsv1 |
                            asio::ssl::context::no_tlsv1_1 | asio::ssl::context::single_dh_use,
                        error);
    if (error || !configureTrustStore(context, tls)) {
        return std::unexpected(ConnectError::TlsConfigFailed);
    }
    return context;
}

bool isIpLiteral(std::string_view host) {
    asio::error_code error;
    (void)asio::ip::make_address(host, error);
    return !error;
}

bool configureStreamVerification(TlsStream &stream, const std::string &sniHost, bool verifyPeer) {
    asio::error_code error;
    const auto mode = verifyPeer ? (asio::ssl::verify_peer | asio::ssl::verify_fail_if_no_peer_cert)
                                 : asio::ssl::verify_none;
    stream.set_verify_mode(mode, error);
    if (error) {
        return false;
    }
    if (verifyPeer) {
        stream.set_verify_callback(asio::ssl::host_name_verification(sniHost), error);
        if (error) {
            return false;
        }
    }
    if (isIpLiteral(sniHost)) {
        return true;
    }
    return SSL_set_tlsext_host_name(stream.native_handle(), sniHost.c_str()) == 1;
}

void configureTcpKeepalive(TcpSocket &socket) {
    asio::error_code ignore;
    socket.set_option(asio::socket_base::keep_alive(true), ignore);
    const int fd = socket.native_handle();
#if defined(__APPLE__)
    constexpr int keepIdleSeconds = 60;
    (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &keepIdleSeconds, sizeof(keepIdleSeconds));
#elif defined(TCP_KEEPIDLE)
    constexpr int keepIdleSeconds = 60;
    (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &keepIdleSeconds, sizeof(keepIdleSeconds));
#endif
#if defined(TCP_KEEPINTVL)
    constexpr int keepIntervalSeconds = 15;
    (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &keepIntervalSeconds,
                       sizeof(keepIntervalSeconds));
#endif
#if defined(TCP_KEEPCNT)
    constexpr int keepCount = 4;
    (void)::setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &keepCount, sizeof(keepCount));
#endif
}

std::vector<std::string> resolveAddressesWithAsio(std::string_view host) {
    asio::io_context resolverIo;
    asio::ip::tcp::resolver resolver(resolverIo);
    asio::error_code error;
    const auto endpoints = resolver.resolve(std::string(host), /*service=*/"", error);
    if (error) {
        return {};
    }
    std::vector<std::string> addresses;
    for (const auto &entry : endpoints) {
        const std::string addr = entry.endpoint().address().to_string();
        if (std::ranges::find(addresses, addr) == addresses.end()) {
            addresses.push_back(addr);
        }
    }
    return addresses;
}

std::string formatDnsNotice(std::string_view nick, std::string_view host,
                            const std::vector<std::string> &addresses) {
    std::string prefix = nick.empty()
                             ? "DNS " + std::string(host) + ": "
                             : "DNS " + std::string(nick) + " (" + std::string(host) + "): ";
    if (addresses.empty()) {
        return prefix + "lookup failed";
    }
    for (std::size_t i = 0; i < addresses.size(); ++i) {
        if (i > 0) {
            prefix += ", ";
        }
        prefix += addresses[i];
    }
    return prefix;
}

std::optional<TcpSocket> connectTcpSocket(asio::io_context &ioContext, const std::string &host,
                                          std::uint16_t port) {
    asio::error_code error;
    asio::ip::tcp::resolver resolver(ioContext);
    const auto endpoints = resolver.resolve(host, std::to_string(port), error);
    if (error) {
        return std::nullopt;
    }
    TcpSocket socket(ioContext);
    asio::connect(socket, endpoints, error);
    if (error) {
        return std::nullopt;
    }
    configureTcpKeepalive(socket);
    return socket;
}

irc::core::WindowInfo defaultStatusWindow() {
    return irc::core::WindowInfo{1, "status", false, 0, 0};
}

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

    ~Impl() {
        setOnUpdate({});
        disconnect();
    }

    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;
    Impl(Impl &&) = delete;
    Impl &operator=(Impl &&) = delete;

    [[nodiscard]] std::expected<void, ConnectError> connect(ConnectConfig config) {
        if (!isValidConfig(config)) {
            return std::unexpected(ConnectError::InvalidConfig);
        }
        std::lock_guard lifecycleLock(lifecycleMutex_);
        {
            std::lock_guard lock(mutex_);
            lastConfig_ = config;
        }
        disconnectLocked();
        resetTransportState();
        publishState(irc::core::ConnectionState::Connecting);

        const auto established = establishTransport(config);
        if (!established.has_value()) {
            publishDisconnectedReset();
            return std::unexpected(established.error());
        }

        startSession(std::move(config.identity), std::move(config.sasl), config.tls.enabled,
                     config.scrollbackLimit, std::move(config.theme), std::move(config.autoJoin),
                     config.mentionDuration, config.keepalive, std::move(config.startupBanner));
        return {};
    }

    [[nodiscard]] std::expected<void, ConnectError>
    switchServer(std::string_view host, std::optional<std::uint16_t> port, bool tls) {
        ConnectConfig next;
        {
            std::lock_guard lock(mutex_);
            if (lastConfig_.has_value()) {
                next = *lastConfig_;
            } else {
                next.identity = irc::core::Identity{"jak", "jak", "jak"};
            }
            next.theme = theme_;
        }
        next.host = std::string(host);
        next.tls = TlsConfig{tls};
        next.port = port.value_or(tls ? defaultTlsPort : defaultPlainPort);
        next.sasl.reset();
        next.autoJoin.clear();
        next.startupBanner.clear();
        return connect(std::move(next));
    }

    void setDnsResolver(DnsResolver resolver) {
        std::lock_guard lock(mutex_);
        dnsResolver_ = std::move(resolver);
    }

    void resolveDnsHost(std::string_view host) {
        const auto addresses = runDnsResolver(host);
        appendLocalNotice(formatDnsNotice(/*nick=*/"", host, addresses));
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

    void appendLocalNotice(std::string_view text) {
        if (text.empty()) {
            return;
        }
        std::lock_guard lifecycleLock(lifecycleMutex_);
        if (isStopped()) {
            appendLocalNoticeWhenStopped(text);
            return;
        }
        auto promise = std::make_shared<std::promise<void>>();
        auto future = promise->get_future();
        std::string textCopy(text);
        asio::post(ioContext_, [this, promise, textCopy = std::move(textCopy)]() {
            if (session_.has_value() && !closing_) {
                session_->appendLocalNotice(textCopy);
                publishSnapshot();
            }
            promise->set_value();
        });
        future.get();
    }

    void appendBannerLines(const std::vector<irc::core::BannerLine> &lines) {
        if (lines.empty()) {
            return;
        }
        std::lock_guard lifecycleLock(lifecycleMutex_);
        if (isStopped()) {
            appendBannerLinesWhenStopped(lines);
            return;
        }
        auto promise = std::make_shared<std::promise<void>>();
        auto future = promise->get_future();
        std::vector<irc::core::BannerLine> linesCopy = lines;
        asio::post(ioContext_, [this, promise, linesCopy = std::move(linesCopy)]() {
            if (session_.has_value() && !closing_) {
                session_->appendBannerLines(linesCopy);
                publishSnapshot();
            }
            promise->set_value();
        });
        future.get();
    }

    void scrollUp(std::size_t lines) {
        dispatchScroll([lines](irc::core::Session &session) { session.scrollUp(lines); });
    }

    void scrollDown(std::size_t lines) {
        dispatchScroll([lines](irc::core::Session &session) { session.scrollDown(lines); });
    }

    void scrollToBottom() {
        dispatchScroll([](irc::core::Session &session) { session.scrollToBottom(); });
    }

    void scrollNicklistUp(std::size_t lines) {
        dispatchScroll([lines](irc::core::Session &session) { session.scrollNicklistUp(lines); });
    }

    void scrollNicklistDown(std::size_t lines) {
        dispatchScroll([lines](irc::core::Session &session) { session.scrollNicklistDown(lines); });
    }

    void resetNicklistScroll() {
        dispatchScroll([](irc::core::Session &session) { session.resetNicklistScroll(); });
    }

    void setTheme(irc::tui::Theme theme) {
        std::lock_guard lock(mutex_);
        theme_ = std::move(theme);
    }

    void setOnUpdate(std::function<void()> callback) {
        std::unique_lock lock(mutex_);
        onUpdate_ = std::move(callback);
        if (!onUpdate_) {
            stateCv_.wait(lock, [this]() { return callbacksInFlight_ == 0; });
        }
    }

    [[nodiscard]] irc::core::ConnectionState state() const {
        std::lock_guard lock(mutex_);
        return state_;
    }

    [[nodiscard]] irc::core::SaslState saslState() const {
        std::lock_guard lock(mutex_);
        return saslState_;
    }

    [[nodiscard]] bool isTls() const {
        std::lock_guard lock(mutex_);
        return isTls_;
    }

    [[nodiscard]] bool waitForState(irc::core::ConnectionState target,
                                    std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return stateCv_.wait_for(lock, timeout, [this, target]() {
            return callbacksInFlight_ == 0 && state_ == target;
        });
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

    [[nodiscard]] std::optional<std::string> activeMentionChannel() const {
        std::lock_guard lock(mutex_);
        return currentMentionChannelLocked();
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
        std::string mentionChannel = currentMentionChannelLocked().value_or(std::string{});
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
            activeWindow_.scrollOffset,
            activeWindow_.nicklistOffset,
            theme_,
            std::move(mentionChannel),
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
            return callbacksInFlight_ == 0 &&
                   std::ranges::any_of(channels_, [&key](const std::string &joined) {
                       return irc::core::toAsciiLower(joined) == key;
                   });
        });
    }

    [[nodiscard]] bool waitForActiveTarget(std::string_view target,
                                           std::chrono::milliseconds timeout) const {
        const std::string key = irc::core::toAsciiLower(target);
        std::unique_lock lock(mutex_);
        return stateCv_.wait_for(lock, timeout, [this, &key]() {
            return callbacksInFlight_ == 0 && irc::core::toAsciiLower(activeWindow_.target) == key;
        });
    }

    [[nodiscard]] bool waitForBufferCount(std::string_view target, std::size_t count,
                                          std::chrono::milliseconds timeout) const {
        const std::string key = irc::core::toAsciiLower(target);
        std::unique_lock lock(mutex_);
        return stateCv_.wait_for(lock, timeout, [this, &key, count]() {
            if (callbacksInFlight_ != 0) {
                return false;
            }
            const auto found = buffers_.find(key);
            const std::size_t current =
                found == buffers_.end() ? 0 : found->second.entries().size();
            return current >= count;
        });
    }

  private:
    void appendLocalNoticeWhenStopped(std::string_view text) {
        std::function<void()> callback;
        {
            std::lock_guard lock(mutex_);
            const std::string key = irc::core::toAsciiLower(activeWindow_.target);
            const auto [it, inserted] =
                buffers_.try_emplace(key, irc::core::TextBuffer::defaultMaxEntries);
            it->second.append(
                irc::core::BufferEntry{irc::core::EntryKind::System, "", std::string(text)});
            if (onUpdate_) {
                callback = onUpdate_;
                ++callbacksInFlight_;
            }
        }
        invokeUpdateCallback(callback);
        stateCv_.notify_all();
    }

    void appendBannerLinesWhenStopped(const std::vector<irc::core::BannerLine> &lines) {
        std::function<void()> callback;
        {
            std::lock_guard lock(mutex_);
            const auto [it, inserted] =
                buffers_.try_emplace(/*key=*/"status", irc::core::TextBuffer::defaultMaxEntries);
            for (const auto &line : lines) {
                it->second.append(irc::core::BufferEntry{irc::core::EntryKind::Banner, "",
                                                         irc::core::plainTextOf(line), line.spans});
            }
            if (onUpdate_) {
                callback = onUpdate_;
                ++callbacksInFlight_;
            }
        }
        invokeUpdateCallback(callback);
        stateCv_.notify_all();
    }

    template <typename Fn> void dispatchScroll(Fn &&action) {
        std::lock_guard lifecycleLock(lifecycleMutex_);
        if (isStopped()) {
            return;
        }
        auto promise = std::make_shared<std::promise<void>>();
        auto future = promise->get_future();
        asio::post(ioContext_, [this, promise, fn = std::forward<Fn>(action)]() mutable {
            if (canExecuteSessionAction()) {
                fn(*session_);
                publishSnapshot();
            }
            promise->set_value();
        });
        future.get();
    }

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

        publishSnapshot(/*notifyCallback=*/false);
    }

    void resetTransportState() {
        ioContext_.restart();
        mentionTimer_.reset();
        watchdogTimer_.reset();
        mentionTracker_.clear();
        watchdog_.stop();
        transport_.reset();
        sslContext_.reset();
        workGuard_.reset();
        session_.reset();
        readBuffer_.clear();
        outboundQueue_.clear();
        autoJoin_.clear();
        autoJoinSent_ = false;
        writeInFlight_ = false;
        closing_ = false;
        transportClosed_ = false;
        disconnectAfterFlush_ = false;
    }

    [[nodiscard]] std::expected<void, ConnectError>
    establishTransport(const ConnectConfig &config) {
        if (config.tls.enabled) {
            auto context = buildTlsContext(config.tls);
            if (!context.has_value()) {
                return std::unexpected(context.error());
            }
            sslContext_.emplace(std::move(*context));
        }

        auto socket = connectTcpSocket(ioContext_, config.host, config.port);
        if (!socket.has_value()) {
            sslContext_.reset();
            return std::unexpected(ConnectError::ConnectFailed);
        }

        if (!config.tls.enabled) {
            transport_.emplace(std::in_place_type<TcpSocket>, std::move(*socket));
            return {};
        }

        return performTlsHandshake(std::move(*socket), config.host, config.tls);
    }

    [[nodiscard]] std::expected<void, ConnectError>
    performTlsHandshake(TcpSocket socket, const std::string &host, const TlsConfig &tls) {
        transport_.emplace(std::in_place_type<TlsStream>, std::move(socket), *sslContext_);
        auto &stream = std::get<TlsStream>(*transport_);
        const std::string &sniHost = tls.serverName.empty() ? host : tls.serverName;
        if (!configureStreamVerification(stream, sniHost, tls.verifyPeer)) {
            transport_.reset();
            sslContext_.reset();
            return std::unexpected(ConnectError::TlsConfigFailed);
        }
        asio::error_code error;
        stream.handshake(asio::ssl::stream_base::client, error);
        if (error) {
            closeTransport();
            transport_.reset();
            sslContext_.reset();
            return std::unexpected(ConnectError::TlsHandshakeFailed);
        }
        return {};
    }

    void startSession(irc::core::Identity identity, std::optional<irc::core::SaslCredentials> sasl,
                      bool tlsEnabled, std::size_t scrollbackLimit, irc::tui::Theme theme,
                      std::vector<std::string> autoJoin, std::chrono::milliseconds mentionDuration,
                      irc::core::KeepaliveConfig keepalive,
                      std::vector<irc::core::BannerLine> startupBanner) {
        session_.emplace(std::move(identity), std::move(sasl), scrollbackLimit);
        mentionTracker_ = irc::core::MentionTracker(mentionDuration);
        watchdog_ = irc::core::ConnectionWatchdog(keepalive);
        mentionTimer_.emplace(ioContext_);
        watchdogTimer_.emplace(ioContext_);
        autoJoin_ = std::move(autoJoin);
        autoJoinSent_ = false;
        workGuard_.emplace(asio::make_work_guard(ioContext_));

        {
            std::lock_guard lock(mutex_);
            stopped_ = false;
            isTls_ = tlsEnabled;
            theme_ = std::move(theme);
        }

        const auto handshake = session_->onConnected(startupBanner);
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

    void publishDisconnectedReset() {
        {
            std::lock_guard lock(mutex_);
            state_ = irc::core::ConnectionState::Disconnected;
            saslState_ = irc::core::SaslState::Disabled;
            isTls_ = false;
            activeMention_.reset();
        }
        stateCv_.notify_all();
    }

    void invokeUpdateCallback(const std::function<void()> &callback) {
        if (!callback) {
            return;
        }
        struct Guard {
            std::mutex &mutex;
            std::condition_variable &cv;
            std::size_t &inFlight;
            ~Guard() {
                {
                    std::lock_guard lock(mutex);
                    --inFlight;
                }
                cv.notify_all();
            }
        } guard{mutex_, stateCv_, callbacksInFlight_};
        callback();
    }

    void publishSnapshot(bool notifyCallback = true) {
        if (!session_.has_value()) {
            publishState(irc::core::ConnectionState::Disconnected);
            return;
        }
        std::function<void()> callback;
        {
            std::lock_guard lock(mutex_);
            state_ = session_->state();
            saslState_ = session_->saslState();
            nick_ = session_->identity().nick;
            serverName_ = session_->serverName();
            channels_ = session_->channels();
            channelStates_ = session_->channelStates();
            windows_ = session_->windows();
            activeWindow_ = session_->activeWindow();
            buffers_ = session_->buffers();
            activeMention_ = mentionTracker_.activeAlert(std::chrono::steady_clock::now());
            if (notifyCallback && onUpdate_) {
                callback = onUpdate_;
                ++callbacksInFlight_;
            }
        }
        invokeUpdateCallback(callback);
        stateCv_.notify_all();
    }

    [[nodiscard]] bool hasOpenTransport() const {
        if (!transport_.has_value()) {
            return false;
        }
        return std::visit([](const auto &stream) { return stream.lowest_layer().is_open(); },
                          *transport_);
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
        if (!canSend() || !hasOpenTransport()) {
            return;
        }
        writeInFlight_ = true;
        const std::string &payload = outboundQueue_.front();
        std::visit(
            [this, &payload](auto &stream) {
                asio::async_write(
                    stream, asio::buffer(payload.data(), payload.size()),
                    [this](const asio::error_code &error, std::size_t) { onWriteComplete(error); });
            },
            *transport_);
    }

    [[nodiscard]] bool shouldCloseAfterWrite(const asio::error_code &error) const {
        return static_cast<bool>(error) || (disconnectAfterFlush_ && outboundQueue_.empty());
    }

    void onWriteComplete(const asio::error_code &error) {
        writeInFlight_ = false;
        if (!outboundQueue_.empty()) {
            outboundQueue_.pop_front();
        }
        if (closing_ || transportClosed_) {
            return;
        }
        if (shouldCloseAfterWrite(error)) {
            const std::string reason = error ? error.message() : std::string{};
            handleTransportClosed(reason);
            return;
        }
        drainOutbound();
    }

    void startRead() {
        if (closing_ || transportClosed_ || !hasOpenTransport()) {
            return;
        }
        std::visit(
            [this](auto &stream) {
                stream.async_read_some(
                    asio::buffer(readChunk_),
                    [this](const asio::error_code &error, std::size_t bytesTransferred) {
                        onReadComplete(error, bytesTransferred);
                    });
            },
            *transport_);
    }

    void onReadComplete(const asio::error_code &error, std::size_t bytesTransferred) {
        if (closing_ || transportClosed_) {
            return;
        }
        if (bytesTransferred > 0) {
            consumeReadBytes(bytesTransferred);
        }
        if (error) {
            const std::string reason = error.message();
            handleTransportClosed(reason);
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
            if (closing_ || transportClosed_) {
                break;
            }
        }
        if (start > 0) {
            readBuffer_.erase(0, start);
        }
    }

    [[nodiscard]] bool shouldSendAutoJoin() const {
        return !autoJoinSent_ && session_.has_value() &&
               session_->state() == irc::core::ConnectionState::Registered;
    }

    [[nodiscard]] std::vector<irc::proto::Message> collectAutoJoinMessages() {
        if (!shouldSendAutoJoin()) {
            return {};
        }
        autoJoinSent_ = true;
        std::vector<irc::proto::Message> joins;
        for (const auto &channel : autoJoin_) {
            if (auto message = session_->join(channel)) {
                joins.push_back(std::move(*message));
            }
        }
        return joins;
    }

    [[nodiscard]] std::optional<std::string> currentMentionChannelLocked() const {
        if (activeMention_.has_value() &&
            std::chrono::steady_clock::now() < activeMention_->expiresAt) {
            return activeMention_->channel;
        }
        return std::nullopt;
    }

    void cancelMentionTimer() {
        if (mentionTimer_.has_value()) {
            mentionTimer_->cancel();
        }
    }

    void recordMention(std::string_view channel) {
        const auto now = std::chrono::steady_clock::now();
        if (!mentionTracker_.record(channel, now)) {
            return;
        }
        if (const auto expiresAt = mentionTracker_.activeExpiresAt(now);
            expiresAt.has_value() && mentionTimer_.has_value()) {
            mentionTimer_->expires_at(*expiresAt);
            mentionTimer_->async_wait([this](const asio::error_code &error) {
                if (error || closing_ || transportClosed_) {
                    return;
                }
                mentionTracker_.expireIfNeeded(std::chrono::steady_clock::now());
                publishSnapshot(/*notifyCallback=*/true);
            });
        }
    }

    void cancelWatchdogTimer() {
        if (watchdogTimer_.has_value()) {
            watchdogTimer_->cancel();
        }
    }

    void armWatchdogTimer() {
        const auto deadline = watchdog_.nextDeadline();
        if (!deadline.has_value() || !watchdogTimer_.has_value()) {
            return;
        }
        watchdogTimer_->expires_at(*deadline);
        watchdogTimer_->async_wait([this](const asio::error_code &error) {
            if (error || closing_ || transportClosed_) {
                return;
            }
            onWatchdogTimeout();
        });
    }

    void onWatchdogTimeout() {
        const auto decision = watchdog_.poll(std::chrono::steady_clock::now());
        if (decision.action == irc::core::WatchdogAction::SendPing) {
            enqueueMessages({irc::proto::Message{{}, std::nullopt, "PING", {decision.token}}});
            armWatchdogTimer();
            return;
        }
        if (decision.action == irc::core::WatchdogAction::TimedOut) {
            handleTransportClosed(/*reason=*/"Ping timeout");
            return;
        }
        armWatchdogTimer();
    }

    void updateWatchdogAfterLine() {
        const auto now = std::chrono::steady_clock::now();
        if (watchdog_.active()) {
            watchdog_.onActivity(now);
            armWatchdogTimer();
        } else if (session_.has_value() &&
                   session_->state() == irc::core::ConnectionState::Registered) {
            watchdog_.start(now);
            armWatchdogTimer();
        }
    }

    [[nodiscard]] std::vector<std::string> runDnsResolver(std::string_view host) const {
        DnsResolver resolver;
        {
            std::lock_guard lock(mutex_);
            resolver = dnsResolver_;
        }
        return resolver ? resolver(host) : resolveAddressesWithAsio(host);
    }

    void handleIncomingLine(std::string_view line) {
        if (!session_.has_value()) {
            return;
        }
        const auto parsed = irc::proto::parseMessage(line);
        if (!parsed.has_value()) {
            return;
        }
        auto replies = session_->onMessage(*parsed);
        if (const auto errorReason = session_->takeServerErrorReason()) {
            handleTransportClosed(*errorReason);
            return;
        }
        updateWatchdogAfterLine();
        if (const auto dnsReq = session_->takeDnsLookup()) {
            const auto addresses = runDnsResolver(dnsReq->host);
            session_->appendLocalNotice(formatDnsNotice(dnsReq->nick, dnsReq->host, addresses));
        }
        if (const auto mentionedChannel = session_->takeMentionChannel()) {
            recordMention(*mentionedChannel);
        }
        publishSnapshot();
        if (disconnectAfterFlush_) {
            return;
        }
        const auto joins = collectAutoJoinMessages();
        replies.insert(replies.end(), joins.begin(), joins.end());
        enqueueMessages(replies);
    }

    void handleTransportClosed(std::string_view reason = "") {
        if (transportClosed_) {
            return;
        }
        transportClosed_ = true;
        disconnectAfterFlush_ = false;
        cancelMentionTimer();
        cancelWatchdogTimer();
        mentionTracker_.clear();
        watchdog_.stop();
        closeTransport();
        if (!writeInFlight_) {
            outboundQueue_.clear();
        }
        if (session_.has_value()) {
            session_->onDisconnected(reason);
        }
        publishSnapshot(/*notifyCallback=*/true);
    }

    void closeTransport() {
        if (!hasOpenTransport()) {
            return;
        }
        std::visit(
            [](auto &stream) {
                asio::error_code ignore;
                stream.lowest_layer().shutdown(asio::ip::tcp::socket::shutdown_both, ignore);
                stream.lowest_layer().close(ignore);
            },
            *transport_);
    }

    void shutdownOnIoThread() {
        closing_ = true;
        transportClosed_ = true;
        disconnectAfterFlush_ = false;
        cancelMentionTimer();
        cancelWatchdogTimer();
        mentionTracker_.clear();
        watchdog_.stop();
        closeTransport();
        if (session_.has_value()) {
            session_->onDisconnected();
        }
        publishSnapshot(/*notifyCallback=*/false);
        workGuard_.reset();
    }

    std::mutex lifecycleMutex_;
    mutable std::mutex mutex_;
    mutable std::condition_variable stateCv_;
    irc::core::ConnectionState state_ = irc::core::ConnectionState::Disconnected;
    irc::core::SaslState saslState_ = irc::core::SaslState::Disabled;
    bool isTls_ = false;
    std::string nick_;
    std::string serverName_;
    std::vector<std::string> channels_;
    std::map<std::string, irc::core::ChannelState> channelStates_;
    std::vector<irc::core::WindowInfo> windows_{defaultStatusWindow()};
    irc::core::WindowInfo activeWindow_ = defaultStatusWindow();
    std::map<std::string, irc::core::TextBuffer> buffers_;
    std::optional<irc::core::MentionAlert> activeMention_;
    std::optional<ConnectConfig> lastConfig_;
    DnsResolver dnsResolver_;
    irc::tui::Theme theme_ = irc::tui::defaultBitchxTheme();
    std::function<void()> onUpdate_;
    std::size_t callbacksInFlight_ = 0;
    bool stopped_ = true;

    std::optional<irc::core::Session> session_;
    irc::core::MentionTracker mentionTracker_;
    irc::core::ConnectionWatchdog watchdog_;
    std::vector<std::string> autoJoin_;
    bool autoJoinSent_ = false;
    std::array<char, readChunkSize> readChunk_{};
    std::string readBuffer_;
    std::deque<std::string> outboundQueue_;
    bool writeInFlight_ = false;
    bool closing_ = false;
    bool transportClosed_ = false;
    bool disconnectAfterFlush_ = false;

    asio::io_context ioContext_;
    std::optional<asio::steady_timer> mentionTimer_;
    std::optional<asio::steady_timer> watchdogTimer_;
    std::optional<WorkGuard> workGuard_;
    std::optional<asio::ssl::context> sslContext_;
    std::optional<TransportStream> transport_;
    std::thread worker_;
};

IrcClient::IrcClient() : impl_(std::make_unique<Impl>()) {}

IrcClient::~IrcClient() = default;

std::expected<void, ConnectError> IrcClient::connect(ConnectConfig config) {
    return impl_->connect(std::move(config));
}

std::expected<void, ConnectError>
IrcClient::switchServer(std::string_view host, std::optional<std::uint16_t> port, bool tls) {
    return impl_->switchServer(host, port, tls);
}

void IrcClient::disconnect() { impl_->disconnect(); }

void IrcClient::setDnsResolver(DnsResolver resolver) { impl_->setDnsResolver(std::move(resolver)); }

void IrcClient::resolveDnsHost(std::string_view host) { impl_->resolveDnsHost(host); }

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

void IrcClient::appendLocalNotice(std::string_view text) { impl_->appendLocalNotice(text); }

void IrcClient::appendBannerLines(const std::vector<irc::core::BannerLine> &lines) {
    impl_->appendBannerLines(lines);
}

void IrcClient::scrollUp(std::size_t lines) { impl_->scrollUp(lines); }

void IrcClient::scrollDown(std::size_t lines) { impl_->scrollDown(lines); }

void IrcClient::scrollToBottom() { impl_->scrollToBottom(); }

void IrcClient::scrollNicklistUp(std::size_t lines) { impl_->scrollNicklistUp(lines); }

void IrcClient::scrollNicklistDown(std::size_t lines) { impl_->scrollNicklistDown(lines); }

void IrcClient::resetNicklistScroll() { impl_->resetNicklistScroll(); }

void IrcClient::setTheme(irc::tui::Theme theme) { impl_->setTheme(std::move(theme)); }

void IrcClient::setOnUpdate(std::function<void()> callback) {
    impl_->setOnUpdate(std::move(callback));
}

irc::core::ConnectionState IrcClient::state() const { return impl_->state(); }

irc::core::SaslState IrcClient::saslState() const { return impl_->saslState(); }

bool IrcClient::isTls() const { return impl_->isTls(); }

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

std::optional<std::string> IrcClient::activeMentionChannel() const {
    return impl_->activeMentionChannel();
}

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
