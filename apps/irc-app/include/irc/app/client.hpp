#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <irc/core/buffer.hpp>
#include <irc/core/channel.hpp>
#include <irc/core/command.hpp>
#include <irc/core/mention.hpp>
#include <irc/core/sasl.hpp>
#include <irc/core/session.hpp>
#include <irc/core/watchdog.hpp>
#include <irc/tui/theme.hpp>
#include <irc/tui/view.hpp>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace irc::app {

struct TlsConfig {
    bool enabled = false;
    bool verifyPeer = true;
    std::string caCertPem{};
    std::string caCertFile{};
    std::string serverName{};
    bool operator==(const TlsConfig &) const = default;
};

struct ConnectConfig {
    std::string host;
    std::uint16_t port = 6667;
    irc::core::Identity identity;
    TlsConfig tls{};
    std::optional<irc::core::SaslCredentials> sasl = std::nullopt;
    std::size_t scrollbackLimit = irc::core::TextBuffer::defaultMaxEntries;
    irc::tui::Theme theme = irc::tui::defaultBitchxTheme();
    std::vector<std::string> autoJoin{};
    std::chrono::milliseconds mentionDuration = irc::core::MentionTracker::defaultDuration;
    irc::core::KeepaliveConfig keepalive{};
    std::vector<irc::core::BannerLine> startupBanner{};
};

enum class ConnectError {
    InvalidConfig,
    ConnectFailed,
    TlsConfigFailed,
    TlsHandshakeFailed,
};

using DnsResolver = std::function<std::vector<std::string>(std::string_view host)>;

class IrcClient {
  public:
    IrcClient();
    ~IrcClient();

    IrcClient(const IrcClient &) = delete;
    IrcClient &operator=(const IrcClient &) = delete;
    IrcClient(IrcClient &&) = delete;
    IrcClient &operator=(IrcClient &&) = delete;

    [[nodiscard]] std::expected<void, ConnectError> connect(ConnectConfig config);
    [[nodiscard]] std::expected<void, ConnectError>
    switchServer(std::string_view host, std::optional<std::uint16_t> port = std::nullopt,
                 bool tls = false);
    void disconnect();
    void setDnsResolver(DnsResolver resolver);
    void resolveDnsHost(std::string_view host);

    [[nodiscard]] std::expected<void, irc::core::CommandError> join(std::string_view channel);
    [[nodiscard]] std::expected<void, irc::core::CommandError> sendPrivmsg(std::string_view target,
                                                                           std::string_view text);
    [[nodiscard]] std::expected<void, irc::core::ActionError> executeInput(std::string_view input);
    void appendLocalNotice(std::string_view text);
    void appendBannerLines(const std::vector<irc::core::BannerLine> &lines);
    void scrollUp(std::size_t lines);
    void scrollDown(std::size_t lines);
    void scrollToBottom();
    void scrollNicklistUp(std::size_t lines);
    void scrollNicklistDown(std::size_t lines);
    void resetNicklistScroll();
    void setTheme(irc::tui::Theme theme);
    void setOnUpdate(std::function<void()> callback);

    [[nodiscard]] irc::core::ConnectionState state() const;
    [[nodiscard]] irc::core::SaslState saslState() const;
    [[nodiscard]] bool isTls() const;
    [[nodiscard]] bool waitForState(irc::core::ConnectionState target,
                                    std::chrono::milliseconds timeout) const;
    [[nodiscard]] std::vector<std::string> channels() const;
    [[nodiscard]] std::optional<irc::core::ChannelState>
    channelState(std::string_view channel) const;
    [[nodiscard]] std::vector<irc::core::WindowInfo> windows() const;
    [[nodiscard]] irc::core::WindowInfo activeWindow() const;
    [[nodiscard]] std::optional<std::string> activeMentionChannel() const;
    [[nodiscard]] irc::tui::ViewState viewState(std::string_view clockText,
                                                std::string_view inputText = "") const;
    [[nodiscard]] std::vector<irc::core::BufferEntry> bufferEntries(std::string_view target) const;
    [[nodiscard]] std::vector<std::string> bufferLines(std::string_view target) const;
    [[nodiscard]] bool waitForJoined(std::string_view channel,
                                     std::chrono::milliseconds timeout) const;
    [[nodiscard]] bool waitForActiveTarget(std::string_view target,
                                           std::chrono::milliseconds timeout) const;
    [[nodiscard]] bool waitForBufferCount(std::string_view target, std::size_t count,
                                          std::chrono::milliseconds timeout) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
