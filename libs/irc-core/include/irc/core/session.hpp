#pragma once

#include <cstddef>
#include <deque>
#include <expected>
#include <irc/core/buffer.hpp>
#include <irc/core/channel.hpp>
#include <irc/core/sasl.hpp>
#include <irc/proto/ctcp.hpp>
#include <irc/proto/message.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace irc::core {

enum class ConnectionState {
    Disconnected,
    Connecting,
    Registering,
    Registered,
};

enum class CommandError {
    NotRegistered,
    InvalidChannel,
    NotInChannel,
    InvalidTarget,
    InvalidText,
};

enum class ActionError {
    EmptyInput,
    UnknownCommand,
    MissingArgument,
    NotRegistered,
    InvalidChannel,
    NotInChannel,
    InvalidTarget,
    InvalidText,
    WindowNotFound,
    CannotSendToStatus,
};

struct Identity {
    std::string nick;
    std::string user;
    std::string realName;
    bool operator==(const Identity &) const = default;
};

struct WindowInfo {
    std::size_t number = 1;
    std::string target;
    bool hasActivity = false;
    std::size_t scrollOffset = 0;
    std::size_t nicklistOffset = 0;
    bool operator==(const WindowInfo &) const = default;
};

struct ActionResult {
    std::vector<irc::proto::Message> outbound;
    bool quitRequested = false;
    bool operator==(const ActionResult &) const = default;
};

struct DnsLookupRequest {
    std::string nick;
    std::string host;
    bool operator==(const DnsLookupRequest &) const = default;
};

[[nodiscard]] std::string toAsciiLower(std::string_view value);
[[nodiscard]] bool isHostnameOrAddress(std::string_view target);
[[nodiscard]] std::optional<std::string> extractUserhostHost(std::string_view reply,
                                                             std::string_view nick);

class Session {
  public:
    static constexpr std::string_view defaultClientVersion = "jak 0.1.0";

    explicit Session(Identity identity, std::optional<SaslCredentials> sasl = std::nullopt,
                     std::size_t scrollbackLimit = TextBuffer::defaultMaxEntries);

    void setClientVersion(std::string version);
    [[nodiscard]] const std::string &clientVersion() const;

    [[nodiscard]] ConnectionState state() const;
    [[nodiscard]] bool isAway() const;
    [[nodiscard]] SaslState saslState() const;
    [[nodiscard]] std::size_t scrollbackLimit() const;
    [[nodiscard]] const Identity &identity() const;
    [[nodiscard]] const std::string &serverName() const;
    [[nodiscard]] bool isJoined(std::string_view channel) const;
    [[nodiscard]] std::vector<std::string> channels() const;
    [[nodiscard]] std::optional<ChannelState> channelState(std::string_view channel) const;
    [[nodiscard]] std::map<std::string, ChannelState> channelStates() const;
    [[nodiscard]] const TextBuffer *buffer(std::string_view target) const;
    [[nodiscard]] const std::map<std::string, TextBuffer> &buffers() const;
    [[nodiscard]] std::vector<WindowInfo> windows() const;
    [[nodiscard]] WindowInfo activeWindow() const;

    [[nodiscard]] std::vector<irc::proto::Message>
    onConnected(const std::vector<BannerLine> &startupBanner = {});
    [[nodiscard]] std::vector<irc::proto::Message> onMessage(const irc::proto::Message &message);
    [[nodiscard]] std::optional<std::string> takeMentionChannel();
    [[nodiscard]] std::optional<std::string> takeServerErrorReason();
    [[nodiscard]] std::optional<DnsLookupRequest> takeDnsLookup();
    void onDisconnected(std::string_view reason = "");
    void appendLocalNotice(std::string_view text);
    void appendBannerLines(const std::vector<BannerLine> &lines);

    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    join(std::string_view channel) const;
    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    part(std::string_view channel, std::optional<std::string_view> reason = std::nullopt) const;
    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    quit(std::optional<std::string_view> reason = std::nullopt) const;
    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    sendPrivmsg(std::string_view target, std::string_view text);
    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    sendAction(std::string_view target, std::string_view text);
    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    sendCtcp(std::string_view target, std::string_view command, std::string_view params = "") const;
    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    whois(std::string_view nick, std::optional<std::string_view> server = std::nullopt) const;
    [[nodiscard]] std::expected<void, ActionError> selectWindow(std::string_view selector);
    void scrollUp(std::size_t lines);
    void scrollDown(std::size_t lines);
    void scrollToBottom();
    void scrollNicklistUp(std::size_t lines);
    void scrollNicklistDown(std::size_t lines);
    void resetNicklistScroll();
    [[nodiscard]] std::expected<ActionResult, ActionError> executeInput(std::string_view input);

  private:
    struct WindowSlot {
        std::string target;
        bool hasActivity = false;
        std::size_t scrollOffset = 0;
        std::size_t nicklistOffset = 0;
    };

    struct TrackedChannel {
        Channel channel;
        bool receivingNames = false;
    };

    [[nodiscard]] std::size_t activeNicklistMaxOffset() const;
    void resetWindows();
    [[nodiscard]] std::optional<std::vector<irc::proto::Message>>
    handleSaslEvent(const irc::proto::Message &message);
    [[nodiscard]] std::vector<irc::proto::Message> handleCap(const irc::proto::Message &message);
    void recordSaslAdvertisement(const std::vector<std::string> &params, std::size_t listIndex);
    [[nodiscard]] std::vector<irc::proto::Message>
    handleCapLs(const std::vector<std::string> &params, std::string_view sender);
    [[nodiscard]] std::vector<irc::proto::Message>
    handleCapAck(const std::vector<std::string> &params, std::string_view sender);
    [[nodiscard]] std::vector<irc::proto::Message>
    handleCapNak(const std::vector<std::string> &params, std::string_view sender);
    [[nodiscard]] bool canSendSaslPayload(const irc::proto::Message &message) const;
    [[nodiscard]] std::vector<irc::proto::Message>
    handleAuthenticate(const irc::proto::Message &message);
    [[nodiscard]] std::vector<irc::proto::Message>
    handleSaslLoggedIn(const irc::proto::Message &message);
    [[nodiscard]] std::vector<irc::proto::Message>
    handleSaslSuccess(const irc::proto::Message &message);
    [[nodiscard]] std::vector<irc::proto::Message>
    handleSaslFailure(const irc::proto::Message &message);
    [[nodiscard]] std::vector<irc::proto::Message>
    handleSaslAlready(const irc::proto::Message &message);
    void handleSessionEvent(const irc::proto::Message &message);
    void handleWelcome(const irc::proto::Message &message);
    void applyWelcomeParams(const std::vector<std::string> &params);
    void handleJoin(const irc::proto::Message &message);
    void handlePart(const irc::proto::Message &message);
    [[nodiscard]] std::vector<irc::proto::Message>
    handlePrivmsg(const irc::proto::Message &message);
    [[nodiscard]] std::vector<irc::proto::Message>
    handlePrivmsgCtcp(const irc::proto::CtcpMessage &ctcp, std::string_view wireTarget,
                      std::string_view bufferTarget, const std::string &sender);
    [[nodiscard]] std::vector<irc::proto::Message>
    makeCtcpReply(const irc::proto::CtcpMessage &ctcp, const std::string &sender) const;
    void handleChannelNotice(std::string_view target, std::string sender, std::string text);
    void handleNotice(const irc::proto::Message &message);
    void handleError(const irc::proto::Message &message);
    void handleNumericFallback(const irc::proto::Message &message);
    void appendStatusNotice(std::string sender, std::string text);
    void appendActiveNotice(std::string sender, std::string text);
    void handleWhoisUser(const irc::proto::Message &message);
    void handleWhoisServer(const irc::proto::Message &message);
    void handleWhoisText(const irc::proto::Message &message);
    void handleWhoisIdle(const irc::proto::Message &message);
    void handleWhoisEnd(const irc::proto::Message &message);
    void handleWhoisChannels(const irc::proto::Message &message);
    void handleWhoisAccount(const irc::proto::Message &message);
    void handleRplAway(const irc::proto::Message &message);
    void handleUserhost(const irc::proto::Message &message);
    void handleUnaway(const irc::proto::Message &message);
    void handleNowAway(const irc::proto::Message &message);
    void handleListStart(const irc::proto::Message &message);
    void handleListItem(const irc::proto::Message &message);
    void handleListEnd(const irc::proto::Message &message);
    void handleNamReply(const irc::proto::Message &message);
    void handleEndOfNames(const irc::proto::Message &message);
    void handleRplTopic(const irc::proto::Message &message);
    void handleRplNoTopic(const irc::proto::Message &message);
    void handleTopic(const irc::proto::Message &message);
    void handleChannelModeIs(const irc::proto::Message &message);
    void handleMode(const irc::proto::Message &message);
    void handleNick(const irc::proto::Message &message);
    void handleQuit(const irc::proto::Message &message);
    void handleKick(const irc::proto::Message &message);
    void updatePrivmsgWindow(std::string_view wireTarget, std::string_view bufferTarget);
    void recordMentionIfMatched(std::string_view wireTarget, std::string_view sender,
                                std::string_view text);
    TrackedChannel &ensureChannel(std::string_view channel);
    void recordJoinedChannel(const std::string &channel);
    void removeJoinedChannel(std::string_view channel);
    void leaveChannelState(std::string_view channel);
    [[nodiscard]] std::optional<std::size_t> findWindowIndex(std::string_view target) const;
    [[nodiscard]] std::optional<std::size_t> resolveWindowIndex(std::string_view selector) const;
    std::size_t ensureWindow(std::string_view target);
    void activateWindow(std::size_t index);
    void markActivityIfInactive(std::size_t index);
    void removeWindow(std::string_view target);
    void appendToBuffer(std::string_view target, BufferEntry entry);
    [[nodiscard]] std::string_view
    resolvePrivmsgTarget(std::string_view target,
                         const std::optional<irc::proto::Prefix> &prefix) const;
    [[nodiscard]] std::expected<ActionResult, ActionError> executeSay(std::string_view text);
    [[nodiscard]] std::expected<ActionResult, ActionError> executeJoin(std::string_view channel);
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executePart(std::optional<std::string_view> channel, std::optional<std::string_view> reason);
    [[nodiscard]] std::expected<ActionResult, ActionError> executeMsg(std::string_view target,
                                                                      std::string_view text);
    [[nodiscard]] std::expected<ActionResult, ActionError> executeWindow(std::string_view selector);
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeQuit(std::optional<std::string_view> reason);
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeTopic(std::optional<std::string_view> text);
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeMode(std::optional<std::string_view> target, std::string_view modeSpec,
                const std::vector<std::string> &args);
    [[nodiscard]] std::expected<ActionResult, ActionError> executeNick(std::string_view nick);
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeNames(std::optional<std::string_view> channel);
    [[nodiscard]] std::expected<ActionResult, ActionError> executeAction(std::string_view text);
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeCtcp(std::string_view target, std::string_view command, std::string_view params) const;
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeWhois(std::string_view nick, std::optional<std::string_view> server) const;
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeDisconnect(std::optional<std::string_view> reason) const;
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeAway(std::optional<std::string_view> reason) const;
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeList(std::optional<std::string_view> filter) const;
    [[nodiscard]] std::expected<ActionResult, ActionError> executeDns(std::string_view target);
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeKick(std::optional<std::string_view> channel, std::string_view nick,
                std::optional<std::string_view> reason) const;
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeBan(std::optional<std::string_view> channel, std::string_view target) const;
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeKickBan(std::optional<std::string_view> channel, std::string_view nick,
                   std::optional<std::string_view> reason) const;
    [[nodiscard]] std::expected<ActionResult, ActionError>
    executeVoiceMode(std::optional<std::string_view> channel, std::string_view nick,
                     std::string_view modeSpec) const;

    Identity identity_;
    std::string clientVersion_ = std::string(defaultClientVersion);
    std::optional<SaslCredentials> sasl_;
    std::size_t scrollbackLimit_ = TextBuffer::defaultMaxEntries;
    SaslState saslState_ = SaslState::Disabled;
    bool saslAdvertised_ = false;
    ConnectionState state_ = ConnectionState::Disconnected;
    std::string serverName_;
    std::vector<std::string> joinedChannels_;
    std::map<std::string, TrackedChannel> channels_;
    std::vector<WindowSlot> windows_;
    std::size_t activeWindowIndex_ = 0;
    std::map<std::string, TextBuffer> buffers_;
    std::optional<std::string> pendingMentionChannel_;
    std::optional<std::string> pendingServerError_;
    std::deque<std::string> pendingDnsNicks_;
    std::optional<DnsLookupRequest> pendingDnsLookup_;
    bool isAway_ = false;
};

}
