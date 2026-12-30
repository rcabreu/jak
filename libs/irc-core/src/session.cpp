#include <irc/core/command.hpp>
#include <irc/core/mention.hpp>
#include <irc/core/session.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace irc::core {

namespace {

constexpr std::array<char, 6> forbiddenChannelChars{' ', ',', '\r', '\n', '\0', '\x07'};
constexpr std::array<char, 4> forbiddenTargetChars{' ', '\r', '\n', '\0'};
constexpr std::array<char, 3> forbiddenTextChars{'\r', '\n', '\0'};
constexpr std::string_view statusTarget = "status";
constexpr std::string_view nextWindowSelector = "next";
constexpr std::string_view prevWindowSelector = "prev";

template <typename... Ts> struct Overloaded : Ts... {
    using Ts::operator()...;
};

char asciiLowerChar(char character) {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<char>(character - 'A' + 'a');
    }
    return character;
}

bool equalsAsciiIgnoreCase(std::string_view lhs, std::string_view rhs) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    return std::ranges::equal(lhs, rhs, [](char left, char right) {
        return asciiLowerChar(left) == asciiLowerChar(right);
    });
}

bool isChannelPrefix(char character) { return character == '#' || character == '&'; }

bool isChannelName(std::string_view value) {
    return !value.empty() && isChannelPrefix(value.front());
}

template <std::size_t N>
bool containsAny(std::string_view value, const std::array<char, N> &forbidden) {
    return std::ranges::any_of(value, [&forbidden](char character) {
        return std::ranges::find(forbidden, character) != forbidden.end();
    });
}

bool isValidChannel(std::string_view channel) {
    if (channel.size() < 2 || !isChannelPrefix(channel.front())) {
        return false;
    }
    return !containsAny(channel, forbiddenChannelChars);
}

bool isValidTarget(std::string_view target) {
    return !target.empty() && target.front() != ':' && !containsAny(target, forbiddenTargetChars);
}

bool isValidText(std::string_view text) {
    return !text.empty() && !containsAny(text, forbiddenTextChars);
}

bool isValidOptionalReason(std::optional<std::string_view> reason) {
    return !reason.has_value() || isValidText(*reason);
}

bool isValidOptionalTarget(std::optional<std::string_view> target) {
    return !target.has_value() || isValidTarget(*target);
}

bool isAsciiAlnum(char character) {
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
           (character >= '0' && character <= '9');
}

bool isValidCtcpCommand(std::string_view command) {
    return !command.empty() && std::ranges::all_of(command, isAsciiAlnum);
}

bool hasCtcpDelimiter(std::string_view value) {
    return value.find(irc::proto::ctcpDelimiter) != std::string_view::npos;
}

bool isValidCtcpText(std::string_view text) { return isValidText(text) && !hasCtcpDelimiter(text); }

bool isValidCtcpParams(std::string_view params) {
    return params.empty() || isValidCtcpText(params);
}

std::string formatCtcpReplyText(const irc::proto::CtcpMessage &ctcp, std::string_view sender) {
    std::string text = "CTCP " + ctcp.command + " reply from " + std::string(sender);
    if (!ctcp.params.empty()) {
        text += ": " + ctcp.params;
    }
    return text;
}

bool isActiveState(ConnectionState state) {
    return state == ConnectionState::Registering || state == ConnectionState::Registered;
}

bool isAllAsciiDigits(std::string_view value) {
    return !value.empty() && std::ranges::all_of(value, [](char character) {
        return character >= '0' && character <= '9';
    });
}

std::optional<std::size_t> parsePositiveWindowNumber(std::string_view selector) {
    if (!isAllAsciiDigits(selector)) {
        return std::nullopt;
    }
    std::size_t value = 0;
    const auto [ptr, ec] =
        std::from_chars(selector.data(), selector.data() + selector.size(), value);
    if (ec != std::errc{} || ptr != selector.data() + selector.size() || value == 0) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::string_view> asOptionalView(const std::optional<std::string> &value) {
    if (!value.has_value()) {
        return std::nullopt;
    }
    return std::string_view(*value);
}

ActionError mapInputError(InputError error) {
    constexpr std::array<std::pair<InputError, ActionError>, 3> mapping{{
        {InputError::EmptyInput, ActionError::EmptyInput},
        {InputError::UnknownCommand, ActionError::UnknownCommand},
        {InputError::MissingArgument, ActionError::MissingArgument},
    }};
    for (const auto &[from, to] : mapping) {
        if (from == error) {
            return to;
        }
    }
    return ActionError::UnknownCommand;
}

ActionError mapCommandError(CommandError error) {
    constexpr std::array<std::pair<CommandError, ActionError>, 5> mapping{{
        {CommandError::NotRegistered, ActionError::NotRegistered},
        {CommandError::InvalidChannel, ActionError::InvalidChannel},
        {CommandError::NotInChannel, ActionError::NotInChannel},
        {CommandError::InvalidTarget, ActionError::InvalidTarget},
        {CommandError::InvalidText, ActionError::InvalidText},
    }};
    for (const auto &[from, to] : mapping) {
        if (from == error) {
            return to;
        }
    }
    return ActionError::NotRegistered;
}

irc::proto::Message makePong(const irc::proto::Message &ping) {
    return irc::proto::Message{{}, std::nullopt, "PONG", ping.params};
}

irc::proto::Message makeCapEnd() { return irc::proto::Message{{}, std::nullopt, "CAP", {"END"}}; }

bool csvContainsIgnoreCase(std::string_view csv, std::string_view target) {
    std::size_t pos = 0;
    while (pos <= csv.size()) {
        const std::size_t comma = csv.find(',', pos);
        const std::size_t end = comma == std::string_view::npos ? csv.size() : comma;
        if (equalsAsciiIgnoreCase(csv.substr(pos, end - pos), target)) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1;
    }
    return false;
}

bool capTokenSupportsSaslPlain(std::string_view token) {
    if (equalsAsciiIgnoreCase(token, /*rhs=*/"sasl")) {
        return true;
    }
    constexpr std::string_view saslPrefix = "sasl=";
    if (token.size() < saslPrefix.size() ||
        !equalsAsciiIgnoreCase(token.substr(0, saslPrefix.size()), saslPrefix)) {
        return false;
    }
    return csvContainsIgnoreCase(token.substr(saslPrefix.size()), /*target=*/"PLAIN");
}

bool isSaslCapName(std::string_view token) { return equalsAsciiIgnoreCase(token, /*rhs=*/"sasl"); }

bool capListContains(std::string_view capList, bool (*predicate)(std::string_view)) {
    std::size_t pos = 0;
    while (pos < capList.size()) {
        const std::size_t tokenStart = capList.find_first_not_of(' ', pos);
        if (tokenStart == std::string_view::npos) {
            break;
        }
        const std::size_t tokenEnd = capList.find(' ', tokenStart);
        const std::size_t count =
            tokenEnd == std::string_view::npos ? std::string_view::npos : tokenEnd - tokenStart;
        if (predicate(capList.substr(tokenStart, count))) {
            return true;
        }
        pos = tokenEnd;
    }
    return false;
}

bool isMultilineCapLs(const std::vector<std::string> &params) {
    return params.size() >= 4 && params[2] == "*";
}

std::string_view senderView(const std::optional<irc::proto::Prefix> &prefix) {
    return prefix.has_value() ? std::string_view(prefix->name) : std::string_view{};
}

std::vector<std::string> buildPartParams(std::string_view channel,
                                         std::optional<std::string_view> reason) {
    if (reason.has_value()) {
        return {std::string(channel), std::string(*reason)};
    }
    return {std::string(channel)};
}

std::vector<std::string> buildWhoisParams(std::string_view nick,
                                          std::optional<std::string_view> server) {
    if (server.has_value()) {
        return {std::string(*server), std::string(nick)};
    }
    return {std::string(nick)};
}

std::string whoisPrefix(std::string_view nick) { return "[WHOIS " + std::string(nick) + "] "; }

std::optional<std::uint64_t> parseUint64(std::string_view text) {
    if (!isAllAsciiDigits(text)) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::string formatIdleSeconds(std::uint64_t totalSeconds) {
    struct Unit {
        std::uint64_t seconds;
        char suffix;
    };
    constexpr std::array<Unit, 3> higherUnits{{{86400, 'd'}, {3600, 'h'}, {60, 'm'}}};
    std::string result;
    std::uint64_t remaining = totalSeconds;
    for (const auto &unit : higherUnits) {
        const std::uint64_t count = remaining / unit.seconds;
        remaining %= unit.seconds;
        if (count > 0 || !result.empty()) {
            result += std::to_string(count) + unit.suffix + ' ';
        }
    }
    result += std::to_string(remaining) + 's';
    return result;
}

std::string formatIdleDuration(std::string_view secondsText) {
    if (const auto parsed = parseUint64(secondsText)) {
        return formatIdleSeconds(*parsed);
    }
    return std::string(secondsText) + "s";
}

std::string formatPartText(std::string_view sender, std::string_view channel,
                           std::optional<std::string_view> reason) {
    std::string text = std::string(sender) + " has left " + std::string(channel);
    if (reason.has_value()) {
        text += " (" + std::string(*reason) + ")";
    }
    return text;
}

std::optional<std::string_view> optionalNonEmptyParam(const std::vector<std::string> &params,
                                                      std::size_t index) {
    if (index >= params.size() || params[index].empty()) {
        return std::nullopt;
    }
    return std::string_view(params[index]);
}

std::string formatTopicText(std::string_view sender, std::string_view channel,
                            std::string_view topic) {
    if (topic.empty()) {
        return std::string(sender) + " cleared topic of " + std::string(channel);
    }
    return std::string(sender) + " changed topic of " + std::string(channel) +
           " to: " + std::string(topic);
}

std::string formatModeText(std::string_view sender, std::string_view target,
                           std::string_view modeSpec, const std::vector<std::string> &args) {
    std::string text = std::string(sender) + " sets mode " + std::string(modeSpec);
    for (const auto &arg : args) {
        text += " " + arg;
    }
    text += " on " + std::string(target);
    return text;
}

std::string formatQuitText(std::string_view sender, std::optional<std::string_view> reason) {
    std::string text = std::string(sender) + " has quit";
    if (reason.has_value()) {
        text += " (" + std::string(*reason) + ")";
    }
    return text;
}

std::string formatKickText(std::string_view kickedNick, std::string_view channel,
                           std::string_view sender, std::optional<std::string_view> reason) {
    std::string text = std::string(kickedNick) + " was kicked from " + std::string(channel) +
                       " by " + std::string(sender);
    if (reason.has_value()) {
        text += " (" + std::string(*reason) + ")";
    }
    return text;
}

bool areValidModeArgs(const std::vector<std::string> &args) {
    return std::ranges::all_of(args, [](const std::string &arg) { return isValidTarget(arg); });
}

bool isServerNoticeTarget(std::string_view target,
                          const std::optional<irc::proto::Prefix> &prefix) {
    if (equalsAsciiIgnoreCase(target, /*rhs=*/"AUTH") || target == "*") {
        return true;
    }
    return !prefix.has_value() || !prefix->user.has_value();
}

std::string formatUserNoticeText(std::string_view sender, std::string_view text) {
    if (sender.empty()) {
        return std::string(text);
    }
    return "-" + std::string(sender) + "- " + std::string(text);
}

std::string formatDisconnectText(std::string_view reason) {
    if (reason.empty()) {
        return "Disconnected from server";
    }
    return "Disconnected from server (" + std::string(reason) + ")";
}

bool isThreeDigitNumeric(std::string_view command) {
    return command.size() == 3 && isAllAsciiDigits(command);
}

bool isErrorNumeric(std::string_view command) {
    return !command.empty() && (command[0] == '4' || command[0] == '5');
}

std::string joinNumericParams(const std::vector<std::string> &params) {
    std::string joined;
    for (std::size_t index = 1; index < params.size(); ++index) {
        if (params[index].empty()) {
            continue;
        }
        if (!joined.empty()) {
            joined.push_back(' ');
        }
        joined += params[index];
    }
    return joined;
}

std::string formatBanMask(std::string_view target) {
    if (target.find('!') != std::string_view::npos || target.find('@') != std::string_view::npos) {
        return std::string(target);
    }
    return std::string(target) + "!*@*";
}

std::optional<std::string> parseUserhostEntry(std::string_view token, std::string_view nick) {
    const std::size_t eqPos = token.find('=');
    if (eqPos == std::string_view::npos || eqPos == 0) {
        return std::nullopt;
    }
    std::string_view entryNick = token.substr(0, eqPos);
    if (!entryNick.empty() && entryNick.back() == '*') {
        entryNick.remove_suffix(1);
    }
    if (!equalsAsciiIgnoreCase(entryNick, nick)) {
        return std::nullopt;
    }
    const std::string_view userHost = token.substr(eqPos + 1);
    const std::size_t atPos = userHost.find('@');
    if (atPos == std::string_view::npos || atPos + 1 >= userHost.size()) {
        return std::nullopt;
    }
    return std::string(userHost.substr(atPos + 1));
}

}

std::string toAsciiLower(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (char character : value) {
        result.push_back(asciiLowerChar(character));
    }
    return result;
}

bool isHostnameOrAddress(std::string_view target) {
    return target.find('.') != std::string_view::npos || target.find(':') != std::string_view::npos;
}

std::optional<std::string> extractUserhostHost(std::string_view reply, std::string_view nick) {
    std::size_t pos = 0;
    while (pos < reply.size()) {
        while (pos < reply.size() && reply[pos] == ' ') {
            ++pos;
        }
        if (pos >= reply.size()) {
            break;
        }
        const std::size_t nextSpace = reply.find(' ', pos);
        const std::string_view token = nextSpace == std::string_view::npos
                                           ? reply.substr(pos)
                                           : reply.substr(pos, nextSpace - pos);
        if (auto host = parseUserhostEntry(token, nick)) {
            return host;
        }
        pos = nextSpace == std::string_view::npos ? reply.size() : nextSpace + 1;
    }
    return std::nullopt;
}

Session::Session(Identity identity, std::optional<SaslCredentials> sasl,
                 std::size_t scrollbackLimit)
    : identity_(std::move(identity)), sasl_(std::move(sasl)), scrollbackLimit_(scrollbackLimit) {
    resetWindows();
}

void Session::setClientVersion(std::string version) { clientVersion_ = std::move(version); }

const std::string &Session::clientVersion() const { return clientVersion_; }

ConnectionState Session::state() const { return state_; }

bool Session::isAway() const { return isAway_; }

SaslState Session::saslState() const { return saslState_; }

std::size_t Session::scrollbackLimit() const { return scrollbackLimit_; }

const Identity &Session::identity() const { return identity_; }

const std::string &Session::serverName() const { return serverName_; }

bool Session::isJoined(std::string_view channel) const {
    return std::ranges::any_of(joinedChannels_, [channel](const std::string &joined) {
        return equalsAsciiIgnoreCase(joined, channel);
    });
}

std::vector<std::string> Session::channels() const { return joinedChannels_; }

std::optional<ChannelState> Session::channelState(std::string_view channel) const {
    const auto found = channels_.find(toAsciiLower(channel));
    if (found == channels_.end()) {
        return std::nullopt;
    }
    return found->second.channel.snapshot();
}

std::map<std::string, ChannelState> Session::channelStates() const {
    std::map<std::string, ChannelState> result;
    for (const auto &[key, tracked] : channels_) {
        result.emplace(key, tracked.channel.snapshot());
    }
    return result;
}

const TextBuffer *Session::buffer(std::string_view target) const {
    const auto found = buffers_.find(toAsciiLower(target));
    if (found == buffers_.end()) {
        return nullptr;
    }
    return &found->second;
}

const std::map<std::string, TextBuffer> &Session::buffers() const { return buffers_; }

std::vector<WindowInfo> Session::windows() const {
    std::vector<WindowInfo> result;
    result.reserve(windows_.size());
    for (std::size_t index = 0; index < windows_.size(); ++index) {
        result.push_back(WindowInfo{index + 1, windows_[index].target, windows_[index].hasActivity,
                                    windows_[index].scrollOffset, windows_[index].nicklistOffset});
    }
    return result;
}

WindowInfo Session::activeWindow() const {
    const WindowSlot &slot = windows_[activeWindowIndex_];
    return WindowInfo{activeWindowIndex_ + 1, slot.target, slot.hasActivity, slot.scrollOffset,
                      slot.nicklistOffset};
}

std::vector<irc::proto::Message>
Session::onConnected(const std::vector<BannerLine> &startupBanner) {
    state_ = ConnectionState::Registering;
    serverName_.clear();
    joinedChannels_.clear();
    channels_.clear();
    buffers_.clear();
    pendingMentionChannel_.reset();
    pendingServerError_.reset();
    pendingDnsNicks_.clear();
    pendingDnsLookup_.reset();
    isAway_ = false;
    resetWindows();
    appendBannerLines(startupBanner);
    saslAdvertised_ = false;

    std::vector<irc::proto::Message> handshake;
    if (sasl_.has_value()) {
        saslState_ = SaslState::NegotiatingCap;
        handshake.push_back(irc::proto::Message{{}, std::nullopt, "CAP", {"LS", "302"}});
    } else {
        saslState_ = SaslState::Disabled;
    }
    handshake.push_back(irc::proto::Message{{}, std::nullopt, "NICK", {identity_.nick}});
    handshake.push_back(irc::proto::Message{
        {}, std::nullopt, "USER", {identity_.user, "0", "*", identity_.realName}});
    return handshake;
}

std::vector<irc::proto::Message> Session::onMessage(const irc::proto::Message &message) {
    if (!isActiveState(state_)) {
        return {};
    }
    if (message.command == "PING") {
        return {makePong(message)};
    }
    if (auto saslReplies = handleSaslEvent(message)) {
        return std::move(*saslReplies);
    }
    if (message.command == "PRIVMSG") {
        return handlePrivmsg(message);
    }
    handleSessionEvent(message);
    return {};
}

std::optional<std::string> Session::takeMentionChannel() {
    std::optional<std::string> channel = std::move(pendingMentionChannel_);
    pendingMentionChannel_.reset();
    return channel;
}

std::optional<std::string> Session::takeServerErrorReason() {
    std::optional<std::string> reason = std::move(pendingServerError_);
    pendingServerError_.reset();
    return reason;
}

std::optional<DnsLookupRequest> Session::takeDnsLookup() {
    std::optional<DnsLookupRequest> request = std::move(pendingDnsLookup_);
    pendingDnsLookup_.reset();
    return request;
}

void Session::onDisconnected(std::string_view reason) {
    if (state_ == ConnectionState::Disconnected) {
        return;
    }
    state_ = ConnectionState::Disconnected;
    isAway_ = false;
    joinedChannels_.clear();
    channels_.clear();
    pendingMentionChannel_.reset();
    pendingServerError_.reset();
    pendingDnsNicks_.clear();
    pendingDnsLookup_.reset();
    const std::string disconnectText = formatDisconnectText(reason);
    appendToBuffer(statusTarget, BufferEntry{EntryKind::System, "", disconnectText});
    markActivityIfInactive(/*index=*/0);
    if (activeWindowIndex_ != 0 && activeWindowIndex_ < windows_.size()) {
        appendToBuffer(windows_[activeWindowIndex_].target,
                       BufferEntry{EntryKind::System, "", disconnectText});
    }
}

void Session::appendLocalNotice(std::string_view text) {
    if (text.empty()) {
        return;
    }
    appendToBuffer(windows_[activeWindowIndex_].target,
                   BufferEntry{EntryKind::System, "", std::string(text)});
}

void Session::appendBannerLines(const std::vector<BannerLine> &lines) {
    for (const auto &line : lines) {
        appendToBuffer(statusTarget,
                       BufferEntry{EntryKind::Banner, "", plainTextOf(line), line.spans});
    }
}

std::expected<irc::proto::Message, CommandError> Session::join(std::string_view channel) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(CommandError::NotRegistered);
    }
    if (!isValidChannel(channel)) {
        return std::unexpected(CommandError::InvalidChannel);
    }
    return irc::proto::Message{{}, std::nullopt, "JOIN", {std::string(channel)}};
}

std::expected<irc::proto::Message, CommandError>
Session::part(std::string_view channel, std::optional<std::string_view> reason) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(CommandError::NotRegistered);
    }
    if (!isValidChannel(channel)) {
        return std::unexpected(CommandError::InvalidChannel);
    }
    if (!isJoined(channel)) {
        return std::unexpected(CommandError::NotInChannel);
    }
    if (!isValidOptionalReason(reason)) {
        return std::unexpected(CommandError::InvalidText);
    }
    return irc::proto::Message{{}, std::nullopt, "PART", buildPartParams(channel, reason)};
}

std::expected<irc::proto::Message, CommandError>
Session::quit(std::optional<std::string_view> reason) const {
    if (!isActiveState(state_)) {
        return std::unexpected(CommandError::NotRegistered);
    }
    if (!isValidOptionalReason(reason)) {
        return std::unexpected(CommandError::InvalidText);
    }
    std::vector<std::string> params;
    if (reason.has_value()) {
        params.emplace_back(*reason);
    }
    return irc::proto::Message{{}, std::nullopt, "QUIT", std::move(params)};
}

std::expected<irc::proto::Message, CommandError> Session::sendPrivmsg(std::string_view target,
                                                                      std::string_view text) {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(CommandError::NotRegistered);
    }
    if (!isValidTarget(target)) {
        return std::unexpected(CommandError::InvalidTarget);
    }
    if (!isValidText(text)) {
        return std::unexpected(CommandError::InvalidText);
    }
    appendToBuffer(target, BufferEntry{EntryKind::Message, identity_.nick, std::string(text)});
    return irc::proto::Message{
        {}, std::nullopt, "PRIVMSG", {std::string(target), std::string(text)}};
}

std::expected<irc::proto::Message, CommandError> Session::sendAction(std::string_view target,
                                                                     std::string_view text) {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(CommandError::NotRegistered);
    }
    if (!isValidTarget(target)) {
        return std::unexpected(CommandError::InvalidTarget);
    }
    if (!isValidCtcpText(text)) {
        return std::unexpected(CommandError::InvalidText);
    }
    appendToBuffer(target, BufferEntry{EntryKind::Action, identity_.nick, std::string(text)});
    return irc::proto::Message{
        {},
        std::nullopt,
        "PRIVMSG",
        {std::string(target), irc::proto::formatCtcp(/*command=*/"ACTION", text)},
    };
}

std::expected<irc::proto::Message, CommandError> Session::sendCtcp(std::string_view target,
                                                                   std::string_view command,
                                                                   std::string_view params) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(CommandError::NotRegistered);
    }
    if (!isValidTarget(target)) {
        return std::unexpected(CommandError::InvalidTarget);
    }
    if (!isValidCtcpCommand(command)) {
        return std::unexpected(CommandError::InvalidText);
    }
    if (!isValidCtcpParams(params)) {
        return std::unexpected(CommandError::InvalidText);
    }
    return irc::proto::Message{
        {},
        std::nullopt,
        "PRIVMSG",
        {std::string(target), irc::proto::formatCtcp(command, params)},
    };
}

std::expected<irc::proto::Message, CommandError>
Session::whois(std::string_view nick, std::optional<std::string_view> server) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(CommandError::NotRegistered);
    }
    if (!isValidTarget(nick) || !isValidOptionalTarget(server)) {
        return std::unexpected(CommandError::InvalidTarget);
    }
    return irc::proto::Message{{}, std::nullopt, "WHOIS", buildWhoisParams(nick, server)};
}

std::expected<void, ActionError> Session::selectWindow(std::string_view selector) {
    const auto index = resolveWindowIndex(selector);
    if (!index.has_value()) {
        return std::unexpected(ActionError::WindowNotFound);
    }
    activateWindow(*index);
    return {};
}

void Session::scrollUp(std::size_t lines) {
    WindowSlot &slot = windows_[activeWindowIndex_];
    const TextBuffer *buf = buffer(slot.target);
    const std::size_t maxCount = buf != nullptr ? buf->entries().size() : 0;
    if (slot.scrollOffset >= maxCount) {
        slot.scrollOffset = maxCount;
        return;
    }
    const std::size_t remaining = maxCount - slot.scrollOffset;
    slot.scrollOffset += std::min(lines, remaining);
}

void Session::scrollDown(std::size_t lines) {
    WindowSlot &slot = windows_[activeWindowIndex_];
    slot.scrollOffset = lines >= slot.scrollOffset ? 0 : slot.scrollOffset - lines;
}

void Session::scrollToBottom() { windows_[activeWindowIndex_].scrollOffset = 0; }

void Session::scrollNicklistUp(std::size_t lines) {
    WindowSlot &slot = windows_[activeWindowIndex_];
    const std::size_t current = std::min(slot.nicklistOffset, activeNicklistMaxOffset());
    slot.nicklistOffset = lines >= current ? 0 : current - lines;
}

void Session::scrollNicklistDown(std::size_t lines) {
    WindowSlot &slot = windows_[activeWindowIndex_];
    const std::size_t maxOffset = activeNicklistMaxOffset();
    if (slot.nicklistOffset >= maxOffset) {
        slot.nicklistOffset = maxOffset;
        return;
    }
    const std::size_t remaining = maxOffset - slot.nicklistOffset;
    slot.nicklistOffset += std::min(lines, remaining);
}

void Session::resetNicklistScroll() { windows_[activeWindowIndex_].nicklistOffset = 0; }

std::expected<ActionResult, ActionError> Session::executeInput(std::string_view input) {
    const auto parsed = parseUserCommand(input);
    if (!parsed.has_value()) {
        return std::unexpected(mapInputError(parsed.error()));
    }
    return std::visit(
        Overloaded{
            [this](const SayCommand &cmd) { return executeSay(cmd.text); },
            [this](const JoinCommand &cmd) { return executeJoin(cmd.channel); },
            [this](const PartCommand &cmd) {
                return executePart(asOptionalView(cmd.channel), asOptionalView(cmd.reason));
            },
            [this](const MsgCommand &cmd) { return executeMsg(cmd.target, cmd.text); },
            [this](const WindowCommand &cmd) { return executeWindow(cmd.selector); },
            [this](const QuitCommand &cmd) { return executeQuit(asOptionalView(cmd.reason)); },
            [this](const TopicCommand &cmd) { return executeTopic(asOptionalView(cmd.text)); },
            [this](const ModeCommand &cmd) {
                return executeMode(asOptionalView(cmd.target), cmd.modeSpec, cmd.args);
            },
            [this](const NickCommand &cmd) { return executeNick(cmd.nick); },
            [this](const NamesCommand &cmd) { return executeNames(asOptionalView(cmd.channel)); },
            [this](const ActionCommand &cmd) { return executeAction(cmd.text); },
            [this](const CtcpCommand &cmd) {
                return executeCtcp(cmd.target, cmd.command, cmd.params);
            },
            [this](const WhoisCommand &cmd) {
                return executeWhois(cmd.nick, asOptionalView(cmd.server));
            },
            [](const CopyCommand &) -> std::expected<ActionResult, ActionError> {
                return ActionResult{{}, false};
            },
            [](const ServerCommand &) -> std::expected<ActionResult, ActionError> {
                return ActionResult{{}, false};
            },
            [this](const DisconnectCommand &cmd) {
                return executeDisconnect(asOptionalView(cmd.reason));
            },
            [this](const AwayCommand &cmd) { return executeAway(asOptionalView(cmd.reason)); },
            [this](const ListCommand &cmd) { return executeList(asOptionalView(cmd.filter)); },
            [this](const DnsCommand &cmd) { return executeDns(cmd.target); },
            [this](const KickCommand &cmd) {
                return executeKick(asOptionalView(cmd.channel), cmd.nick,
                                   asOptionalView(cmd.reason));
            },
            [this](const BanCommand &cmd) {
                return executeBan(asOptionalView(cmd.channel), cmd.target);
            },
            [this](const KickBanCommand &cmd) {
                return executeKickBan(asOptionalView(cmd.channel), cmd.nick,
                                      asOptionalView(cmd.reason));
            },
            [this](const VoiceCommand &cmd) {
                return executeVoiceMode(asOptionalView(cmd.channel), cmd.nick, /*modeSpec=*/"+v");
            },
            [this](const DevoiceCommand &cmd) {
                return executeVoiceMode(asOptionalView(cmd.channel), cmd.nick, /*modeSpec=*/"-v");
            },
        },
        *parsed);
}

std::size_t Session::activeNicklistMaxOffset() const {
    const auto found = channels_.find(toAsciiLower(windows_[activeWindowIndex_].target));
    if (found == channels_.end()) {
        return 0;
    }
    const std::size_t memberCount = found->second.channel.snapshot().members.size();
    return memberCount > 0 ? memberCount - 1 : 0;
}

void Session::resetWindows() {
    windows_ = {WindowSlot{std::string(statusTarget), false, 0, 0}};
    activeWindowIndex_ = 0;
}

std::optional<std::vector<irc::proto::Message>>
Session::handleSaslEvent(const irc::proto::Message &message) {
    using Handler = std::vector<irc::proto::Message> (Session::*)(const irc::proto::Message &);
    struct HandlerEntry {
        std::string_view command;
        Handler handler;
    };
    constexpr std::array<HandlerEntry, 8> handlers{{
        {"CAP", &Session::handleCap},
        {"AUTHENTICATE", &Session::handleAuthenticate},
        {"900", &Session::handleSaslLoggedIn},
        {"903", &Session::handleSaslSuccess},
        {"904", &Session::handleSaslFailure},
        {"905", &Session::handleSaslFailure},
        {"906", &Session::handleSaslFailure},
        {"907", &Session::handleSaslAlready},
    }};
    for (const auto &entry : handlers) {
        if (entry.command == message.command) {
            return (this->*entry.handler)(message);
        }
    }
    return std::nullopt;
}

std::vector<irc::proto::Message> Session::handleCap(const irc::proto::Message &message) {
    if (saslState_ != SaslState::NegotiatingCap || message.params.size() < 2) {
        return {};
    }
    using CapHandler = std::vector<irc::proto::Message> (Session::*)(
        const std::vector<std::string> &, std::string_view);
    constexpr std::array<std::pair<std::string_view, CapHandler>, 3> subcommands{{
        {"LS", &Session::handleCapLs},
        {"ACK", &Session::handleCapAck},
        {"NAK", &Session::handleCapNak},
    }};
    for (const auto &[name, handler] : subcommands) {
        if (equalsAsciiIgnoreCase(message.params[1], name)) {
            return (this->*handler)(message.params, senderView(message.prefix));
        }
    }
    return {};
}

void Session::recordSaslAdvertisement(const std::vector<std::string> &params,
                                      std::size_t listIndex) {
    if (listIndex < params.size() &&
        capListContains(params[listIndex], capTokenSupportsSaslPlain)) {
        saslAdvertised_ = true;
    }
}

std::vector<irc::proto::Message> Session::handleCapLs(const std::vector<std::string> &params,
                                                      std::string_view sender) {
    const bool multiline = isMultilineCapLs(params);
    recordSaslAdvertisement(params, multiline ? 3 : 2);
    if (multiline) {
        return {};
    }
    if (saslAdvertised_) {
        return {irc::proto::Message{{}, std::nullopt, "CAP", {"REQ", "sasl"}}};
    }
    saslState_ = SaslState::Failed;
    appendToBuffer(statusTarget, BufferEntry{EntryKind::System, std::string(sender),
                                             "SASL not supported by server"});
    return {makeCapEnd()};
}

std::vector<irc::proto::Message> Session::handleCapAck(const std::vector<std::string> &params,
                                                       std::string_view) {
    if (params.size() < 3 || !capListContains(params[2], isSaslCapName)) {
        return {};
    }
    saslState_ = SaslState::Authenticating;
    return {irc::proto::Message{{}, std::nullopt, "AUTHENTICATE", {"PLAIN"}}};
}

std::vector<irc::proto::Message> Session::handleCapNak(const std::vector<std::string> &params,
                                                       std::string_view sender) {
    if (params.size() < 3 || !capListContains(params[2], isSaslCapName)) {
        return {};
    }
    saslState_ = SaslState::Failed;
    appendToBuffer(statusTarget,
                   BufferEntry{EntryKind::System, std::string(sender), "SASL capability rejected"});
    return {makeCapEnd()};
}

bool Session::canSendSaslPayload(const irc::proto::Message &message) const {
    return saslState_ == SaslState::Authenticating && sasl_.has_value() &&
           !message.params.empty() && message.params[0] == "+";
}

std::vector<irc::proto::Message> Session::handleAuthenticate(const irc::proto::Message &message) {
    if (!canSendSaslPayload(message)) {
        return {};
    }
    std::vector<irc::proto::Message> replies;
    for (const auto &chunk : chunkSaslPayload(encodeSaslPlain(*sasl_))) {
        replies.push_back(irc::proto::Message{{}, std::nullopt, "AUTHENTICATE", {chunk}});
    }
    return replies;
}

std::vector<irc::proto::Message> Session::handleSaslLoggedIn(const irc::proto::Message &message) {
    const std::string text =
        message.params.size() >= 4 ? message.params[3] : std::string("Logged in via SASL");
    appendToBuffer(statusTarget,
                   BufferEntry{EntryKind::System, std::string(senderView(message.prefix)), text});
    return {};
}

std::vector<irc::proto::Message> Session::handleSaslSuccess(const irc::proto::Message &message) {
    if (saslState_ != SaslState::Authenticating) {
        return {};
    }
    saslState_ = SaslState::Succeeded;
    const std::string text = message.params.size() >= 2
                                 ? message.params[1]
                                 : std::string("SASL authentication successful");
    appendToBuffer(statusTarget,
                   BufferEntry{EntryKind::System, std::string(senderView(message.prefix)), text});
    return {makeCapEnd()};
}

std::vector<irc::proto::Message> Session::handleSaslFailure(const irc::proto::Message &message) {
    if (saslState_ != SaslState::Authenticating) {
        return {};
    }
    saslState_ = SaslState::Failed;
    const std::string text =
        message.params.size() >= 2 ? message.params[1] : std::string("SASL authentication failed");
    appendToBuffer(statusTarget,
                   BufferEntry{EntryKind::System, std::string(senderView(message.prefix)), text});
    return {makeCapEnd()};
}

std::vector<irc::proto::Message> Session::handleSaslAlready(const irc::proto::Message &) {
    if (saslState_ != SaslState::Authenticating) {
        return {};
    }
    saslState_ = SaslState::Succeeded;
    return {makeCapEnd()};
}

void Session::handleSessionEvent(const irc::proto::Message &message) {
    using Handler = void (Session::*)(const irc::proto::Message &);
    struct HandlerEntry {
        std::string_view command;
        Handler handler;
    };
    constexpr std::array<HandlerEntry, 30> handlers{{
        {"001", &Session::handleWelcome},       {"JOIN", &Session::handleJoin},
        {"PART", &Session::handlePart},         {"NOTICE", &Session::handleNotice},
        {"ERROR", &Session::handleError},       {"353", &Session::handleNamReply},
        {"366", &Session::handleEndOfNames},    {"332", &Session::handleRplTopic},
        {"331", &Session::handleRplNoTopic},    {"TOPIC", &Session::handleTopic},
        {"324", &Session::handleChannelModeIs}, {"MODE", &Session::handleMode},
        {"NICK", &Session::handleNick},         {"QUIT", &Session::handleQuit},
        {"KICK", &Session::handleKick},         {"301", &Session::handleRplAway},
        {"302", &Session::handleUserhost},      {"305", &Session::handleUnaway},
        {"306", &Session::handleNowAway},       {"311", &Session::handleWhoisUser},
        {"312", &Session::handleWhoisServer},   {"313", &Session::handleWhoisText},
        {"317", &Session::handleWhoisIdle},     {"318", &Session::handleWhoisEnd},
        {"319", &Session::handleWhoisChannels}, {"321", &Session::handleListStart},
        {"322", &Session::handleListItem},      {"323", &Session::handleListEnd},
        {"330", &Session::handleWhoisAccount},  {"671", &Session::handleWhoisText},
    }};
    for (const auto &entry : handlers) {
        if (entry.command == message.command) {
            (this->*entry.handler)(message);
            return;
        }
    }
    if (isThreeDigitNumeric(message.command)) {
        handleNumericFallback(message);
    }
}

void Session::handleWelcome(const irc::proto::Message &message) {
    if (state_ != ConnectionState::Registering) {
        return;
    }
    state_ = ConnectionState::Registered;
    if (message.prefix.has_value()) {
        serverName_ = message.prefix->name;
    }
    applyWelcomeParams(message.params);
}

void Session::applyWelcomeParams(const std::vector<std::string> &params) {
    if (params.empty()) {
        return;
    }
    if (!params[0].empty()) {
        identity_.nick = params[0];
    }
    if (params.size() >= 2) {
        appendToBuffer(statusTarget, BufferEntry{EntryKind::System, serverName_, params[1]});
    }
}

void Session::handleJoin(const irc::proto::Message &message) {
    if (message.params.empty()) {
        return;
    }
    const std::string &channel = message.params[0];
    const std::string sender(senderView(message.prefix));
    if (equalsAsciiIgnoreCase(sender, identity_.nick)) {
        recordJoinedChannel(channel);
        activateWindow(ensureWindow(channel));
    }
    ensureChannel(channel).channel.addMember(sender);
    appendToBuffer(channel, BufferEntry{EntryKind::Join, sender, channel});
}

void Session::handlePart(const irc::proto::Message &message) {
    if (message.params.empty()) {
        return;
    }
    const std::string &channel = message.params[0];
    const std::string sender(senderView(message.prefix));
    const auto reason = optionalNonEmptyParam(message.params, /*index=*/1);
    appendToBuffer(channel,
                   BufferEntry{EntryKind::System, sender, formatPartText(sender, channel, reason)});
    if (equalsAsciiIgnoreCase(sender, identity_.nick)) {
        leaveChannelState(channel);
    } else if (const auto found = channels_.find(toAsciiLower(channel)); found != channels_.end()) {
        found->second.channel.removeMember(sender);
    }
}

std::vector<irc::proto::Message> Session::handlePrivmsg(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return {};
    }
    const std::string &target = message.params[0];
    const std::string &text = message.params[1];
    const std::string sender(senderView(message.prefix));
    const std::string_view bufferTarget = resolvePrivmsgTarget(target, message.prefix);
    if (const auto ctcp = irc::proto::parseCtcp(text)) {
        return handlePrivmsgCtcp(*ctcp, target, bufferTarget, sender);
    }
    appendToBuffer(bufferTarget, BufferEntry{EntryKind::Message, sender, text});
    updatePrivmsgWindow(target, bufferTarget);
    recordMentionIfMatched(target, sender, text);
    return {};
}

std::vector<irc::proto::Message> Session::handlePrivmsgCtcp(const irc::proto::CtcpMessage &ctcp,
                                                            std::string_view wireTarget,
                                                            std::string_view bufferTarget,
                                                            const std::string &sender) {
    if (ctcp.command == "ACTION") {
        appendToBuffer(bufferTarget, BufferEntry{EntryKind::Action, sender, ctcp.params});
        updatePrivmsgWindow(wireTarget, bufferTarget);
        recordMentionIfMatched(wireTarget, sender, ctcp.params);
        return {};
    }
    appendToBuffer(statusTarget, BufferEntry{EntryKind::System, sender,
                                             "CTCP " + ctcp.command + " from " + sender});
    return makeCtcpReply(ctcp, sender);
}

std::vector<irc::proto::Message> Session::makeCtcpReply(const irc::proto::CtcpMessage &ctcp,
                                                        const std::string &sender) const {
    if (sender.empty()) {
        return {};
    }
    if (ctcp.command == "VERSION") {
        return {irc::proto::Message{
            {},
            std::nullopt,
            "NOTICE",
            {sender, irc::proto::formatCtcp(/*command=*/"VERSION", clientVersion_)},
        }};
    }
    if (ctcp.command == "PING") {
        return {irc::proto::Message{
            {},
            std::nullopt,
            "NOTICE",
            {sender, irc::proto::formatCtcp(/*command=*/"PING", ctcp.params)},
        }};
    }
    return {};
}

void Session::handleChannelNotice(std::string_view target, std::string sender, std::string text) {
    appendToBuffer(target, BufferEntry{EntryKind::System, std::move(sender), std::move(text)});
    if (const auto index = findWindowIndex(target)) {
        markActivityIfInactive(*index);
    }
}

void Session::handleNotice(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string &target = message.params[0];
    const std::string &text = message.params[1];
    const std::string sender(senderView(message.prefix));
    if (const auto ctcp = irc::proto::parseCtcp(text)) {
        appendToBuffer(statusTarget,
                       BufferEntry{EntryKind::System, sender, formatCtcpReplyText(*ctcp, sender)});
        return;
    }
    if (isChannelName(target)) {
        handleChannelNotice(target, sender, text);
        return;
    }
    const std::string formatted =
        isServerNoticeTarget(target, message.prefix) ? text : formatUserNoticeText(sender, text);
    appendStatusNotice(sender, formatted);
}

void Session::handleError(const irc::proto::Message &message) {
    const auto reason = optionalNonEmptyParam(message.params, /*index=*/0);
    const std::string resolvedReason =
        reason.has_value() ? std::string(*reason) : "Server closed connection";
    const std::string text = "ERROR: " + resolvedReason;
    appendStatusNotice(serverName_, text);
    if (activeWindowIndex_ != 0 && activeWindowIndex_ < windows_.size()) {
        appendToBuffer(windows_[activeWindowIndex_].target,
                       BufferEntry{EntryKind::System, serverName_, text});
    }
    if (!pendingServerError_.has_value()) {
        pendingServerError_ = resolvedReason;
    }
}

void Session::handleNumericFallback(const irc::proto::Message &message) {
    const std::string joined = joinNumericParams(message.params);
    if (joined.empty()) {
        return;
    }
    const std::string sender(senderView(message.prefix));
    if (isErrorNumeric(message.command)) {
        appendStatusNotice(sender, "[" + message.command + "] " + joined);
        return;
    }
    appendToBuffer(statusTarget, BufferEntry{EntryKind::System, sender, joined});
}

void Session::appendStatusNotice(std::string sender, std::string text) {
    appendToBuffer(statusTarget,
                   BufferEntry{EntryKind::System, std::move(sender), std::move(text)});
    markActivityIfInactive(/*index=*/0);
}

void Session::appendActiveNotice(std::string sender, std::string text) {
    appendToBuffer(windows_[activeWindowIndex_].target,
                   BufferEntry{EntryKind::System, std::move(sender), std::move(text)});
}

void Session::handleWhoisUser(const irc::proto::Message &message) {
    if (message.params.size() < 6) {
        return;
    }
    const std::string text = whoisPrefix(message.params[1]) + message.params[2] + "@" +
                             message.params[3] + " (" + message.params[5] + ")";
    appendActiveNotice(std::string(senderView(message.prefix)), text);
}

void Session::handleWhoisServer(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    std::string text = whoisPrefix(message.params[1]) + "server: " + message.params[2];
    if (const auto info = optionalNonEmptyParam(message.params, /*index=*/3)) {
        text += " (" + std::string(*info) + ")";
    }
    appendActiveNotice(std::string(senderView(message.prefix)), std::move(text));
}

void Session::handleWhoisText(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    appendActiveNotice(std::string(senderView(message.prefix)),
                       whoisPrefix(message.params[1]) + message.params[2]);
}

void Session::handleWhoisIdle(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    appendActiveNotice(std::string(senderView(message.prefix)),
                       whoisPrefix(message.params[1]) +
                           "idle: " + formatIdleDuration(message.params[2]));
}

void Session::handleWhoisEnd(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return;
    }
    appendActiveNotice(std::string(senderView(message.prefix)),
                       whoisPrefix(message.params[1]) + "End of WHOIS");
}

void Session::handleWhoisChannels(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    appendActiveNotice(std::string(senderView(message.prefix)),
                       whoisPrefix(message.params[1]) + "channels: " + message.params[2]);
}

void Session::handleWhoisAccount(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    appendActiveNotice(std::string(senderView(message.prefix)),
                       whoisPrefix(message.params[1]) + "account: " + message.params[2]);
}

void Session::handleRplAway(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    appendActiveNotice(serverName_, "[AWAY] " + message.params[1] + ": " + message.params[2]);
}

void Session::handleUserhost(const irc::proto::Message &message) {
    if (pendingDnsNicks_.empty()) {
        return;
    }
    const std::string nick = std::move(pendingDnsNicks_.front());
    pendingDnsNicks_.pop_front();
    const std::string_view reply =
        message.params.size() >= 2 ? std::string_view(message.params[1]) : std::string_view{};
    const auto host = extractUserhostHost(reply, nick);
    if (!host.has_value()) {
        appendActiveNotice(serverName_, "DNS: No such nick " + nick);
        return;
    }
    pendingDnsLookup_ = DnsLookupRequest{nick, *host};
}

void Session::handleUnaway(const irc::proto::Message &message) {
    isAway_ = false;
    const auto param = optionalNonEmptyParam(message.params, /*index=*/1);
    const std::string text =
        param.has_value() ? std::string(*param) : "You are no longer marked as being away";
    appendActiveNotice(serverName_, text);
}

void Session::handleNowAway(const irc::proto::Message &message) {
    isAway_ = true;
    const auto param = optionalNonEmptyParam(message.params, /*index=*/1);
    const std::string text =
        param.has_value() ? std::string(*param) : "You have been marked as being away";
    appendActiveNotice(serverName_, text);
}

void Session::handleListStart(const irc::proto::Message &) {
    appendActiveNotice(serverName_, /*text=*/"Channel list:");
}

void Session::handleListItem(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    std::string line = "LIST " + message.params[1] + " (" + message.params[2] + ")";
    if (message.params.size() >= 4 && !message.params[3].empty()) {
        line += ": " + message.params[3];
    }
    appendActiveNotice(serverName_, std::move(line));
}

void Session::handleListEnd(const irc::proto::Message &message) {
    const auto param = optionalNonEmptyParam(message.params, /*index=*/1);
    const std::string text = param.has_value() ? std::string(*param) : "End of /LIST";
    appendActiveNotice(serverName_, text);
}

void Session::handleNamReply(const irc::proto::Message &message) {
    if (message.params.size() < 4) {
        return;
    }
    TrackedChannel &tracked = ensureChannel(message.params[2]);
    const bool resetExisting = !tracked.receivingNames;
    tracked.receivingNames = true;
    tracked.channel.applyNames(message.params[3], resetExisting);
}

void Session::handleEndOfNames(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return;
    }
    if (const auto found = channels_.find(toAsciiLower(message.params[1]));
        found != channels_.end()) {
        found->second.receivingNames = false;
    }
}

void Session::handleRplTopic(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    const std::string &channel = message.params[1];
    const std::string &topic = message.params[2];
    ensureChannel(channel).channel.setTopic(topic);
    appendToBuffer(channel, BufferEntry{EntryKind::System, std::string(senderView(message.prefix)),
                                        "Topic for " + channel + ": " + topic});
}

void Session::handleRplNoTopic(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string &channel = message.params[1];
    ensureChannel(channel).channel.setTopic(/*topic=*/"");
    appendToBuffer(channel, BufferEntry{EntryKind::System, std::string(senderView(message.prefix)),
                                        "No topic is set for " + channel});
}

void Session::handleTopic(const irc::proto::Message &message) {
    if (message.params.empty()) {
        return;
    }
    const std::string &channel = message.params[0];
    const std::string_view topic =
        message.params.size() >= 2 ? std::string_view(message.params[1]) : std::string_view{};
    const std::string sender(senderView(message.prefix));
    ensureChannel(channel).channel.setTopic(topic);
    appendToBuffer(channel,
                   BufferEntry{EntryKind::System, sender, formatTopicText(sender, channel, topic)});
}

void Session::handleChannelModeIs(const irc::proto::Message &message) {
    if (message.params.size() < 3) {
        return;
    }
    const std::vector<std::string> args(message.params.begin() + 3, message.params.end());
    ensureChannel(message.params[1]).channel.applyModeChanges(message.params[2], args);
}

void Session::handleMode(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string &target = message.params[0];
    const auto found = channels_.find(toAsciiLower(target));
    if (found == channels_.end()) {
        return;
    }
    const std::string &modeSpec = message.params[1];
    const std::vector<std::string> args(message.params.begin() + 2, message.params.end());
    found->second.channel.applyModeChanges(modeSpec, args);
    const std::string sender(senderView(message.prefix));
    appendToBuffer(target, BufferEntry{EntryKind::System, sender,
                                       formatModeText(sender, target, modeSpec, args)});
}

void Session::handleNick(const irc::proto::Message &message) {
    if (message.params.empty() || message.params[0].empty()) {
        return;
    }
    const std::string sender(senderView(message.prefix));
    const std::string &newNick = message.params[0];
    if (equalsAsciiIgnoreCase(sender, identity_.nick)) {
        identity_.nick = newNick;
    }
    const std::string text = sender + " is now known as " + newNick;
    for (auto &[key, tracked] : channels_) {
        if (tracked.channel.renameMember(sender, newNick)) {
            appendToBuffer(tracked.channel.name(), BufferEntry{EntryKind::System, sender, text});
        }
    }
}

void Session::handleQuit(const irc::proto::Message &message) {
    const std::string sender(senderView(message.prefix));
    const auto reason = optionalNonEmptyParam(message.params, /*index=*/0);
    const std::string text = formatQuitText(sender, reason);
    for (auto &[key, tracked] : channels_) {
        if (tracked.channel.removeMember(sender)) {
            appendToBuffer(tracked.channel.name(), BufferEntry{EntryKind::System, sender, text});
        }
    }
}

void Session::handleKick(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string &channel = message.params[0];
    const std::string &kickedNick = message.params[1];
    const std::string sender(senderView(message.prefix));
    const auto reason = optionalNonEmptyParam(message.params, /*index=*/2);
    appendToBuffer(channel, BufferEntry{EntryKind::System, sender,
                                        formatKickText(kickedNick, channel, sender, reason)});
    if (equalsAsciiIgnoreCase(kickedNick, identity_.nick)) {
        leaveChannelState(channel);
    } else if (const auto found = channels_.find(toAsciiLower(channel)); found != channels_.end()) {
        found->second.channel.removeMember(kickedNick);
    }
}

void Session::recordMentionIfMatched(std::string_view wireTarget, std::string_view sender,
                                     std::string_view text) {
    if (pendingMentionChannel_.has_value() || !isChannelName(wireTarget) ||
        equalsAsciiIgnoreCase(sender, identity_.nick)) {
        return;
    }
    if (containsNickMention(text, identity_.nick)) {
        pendingMentionChannel_ = std::string(wireTarget);
    }
}

void Session::updatePrivmsgWindow(std::string_view wireTarget, std::string_view bufferTarget) {
    if (isChannelName(bufferTarget)) {
        if (const auto index = findWindowIndex(bufferTarget)) {
            markActivityIfInactive(*index);
        }
        return;
    }
    if (!equalsAsciiIgnoreCase(wireTarget, identity_.nick) ||
        equalsAsciiIgnoreCase(bufferTarget, statusTarget)) {
        return;
    }
    markActivityIfInactive(ensureWindow(bufferTarget));
}

Session::TrackedChannel &Session::ensureChannel(std::string_view channel) {
    const std::string key = toAsciiLower(channel);
    const auto [it, inserted] =
        channels_.try_emplace(key, TrackedChannel{Channel(std::string(channel)), false});
    return it->second;
}

void Session::recordJoinedChannel(const std::string &channel) {
    if (!isJoined(channel)) {
        joinedChannels_.push_back(channel);
    }
}

void Session::removeJoinedChannel(std::string_view channel) {
    std::erase_if(joinedChannels_, [channel](const std::string &joined) {
        return equalsAsciiIgnoreCase(joined, channel);
    });
}

void Session::leaveChannelState(std::string_view channel) {
    removeJoinedChannel(channel);
    channels_.erase(toAsciiLower(channel));
    removeWindow(channel);
}

std::optional<std::size_t> Session::findWindowIndex(std::string_view target) const {
    for (std::size_t index = 0; index < windows_.size(); ++index) {
        if (equalsAsciiIgnoreCase(windows_[index].target, target)) {
            return index;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> Session::resolveWindowIndex(std::string_view selector) const {
    if (equalsAsciiIgnoreCase(selector, nextWindowSelector)) {
        return (activeWindowIndex_ + 1) % windows_.size();
    }
    if (equalsAsciiIgnoreCase(selector, prevWindowSelector)) {
        return (activeWindowIndex_ + windows_.size() - 1) % windows_.size();
    }
    if (const auto number = parsePositiveWindowNumber(selector)) {
        if (*number <= windows_.size()) {
            return *number - 1;
        }
        return std::nullopt;
    }
    return findWindowIndex(selector);
}

std::size_t Session::ensureWindow(std::string_view target) {
    if (const auto existing = findWindowIndex(target)) {
        return *existing;
    }
    windows_.push_back(WindowSlot{std::string(target), false, 0, 0});
    return windows_.size() - 1;
}

void Session::activateWindow(std::size_t index) {
    activeWindowIndex_ = index;
    windows_[activeWindowIndex_].hasActivity = false;
}

void Session::markActivityIfInactive(std::size_t index) {
    if (index != activeWindowIndex_) {
        windows_[index].hasActivity = true;
    }
}

void Session::removeWindow(std::string_view target) {
    const auto index = findWindowIndex(target);
    if (!index.has_value() || *index == 0) {
        return;
    }
    windows_.erase(windows_.begin() + static_cast<std::ptrdiff_t>(*index));
    if (activeWindowIndex_ == *index) {
        activeWindowIndex_ = 0;
    } else if (activeWindowIndex_ > *index) {
        --activeWindowIndex_;
    }
}

void Session::appendToBuffer(std::string_view target, BufferEntry entry) {
    const auto [it, inserted] = buffers_.try_emplace(toAsciiLower(target), scrollbackLimit_);
    it->second.append(std::move(entry));
}

std::string_view
Session::resolvePrivmsgTarget(std::string_view target,
                              const std::optional<irc::proto::Prefix> &prefix) const {
    if (isChannelName(target)) {
        return target;
    }
    if (equalsAsciiIgnoreCase(target, identity_.nick)) {
        const std::string_view sender = senderView(prefix);
        return sender.empty() ? statusTarget : sender;
    }
    return target;
}

std::expected<ActionResult, ActionError> Session::executeSay(std::string_view text) {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    if (activeWindowIndex_ == 0) {
        return std::unexpected(ActionError::CannotSendToStatus);
    }
    const auto message = sendPrivmsg(windows_[activeWindowIndex_].target, text);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, false};
}

std::expected<ActionResult, ActionError> Session::executeJoin(std::string_view channel) {
    const auto message = join(channel);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, false};
}

std::expected<ActionResult, ActionError>
Session::executePart(std::optional<std::string_view> channel,
                     std::optional<std::string_view> reason) {
    const std::string_view targetChannel =
        channel.has_value() ? *channel : std::string_view(windows_[activeWindowIndex_].target);
    const auto message = part(targetChannel, reason);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, false};
}

std::expected<ActionResult, ActionError> Session::executeMsg(std::string_view target,
                                                             std::string_view text) {
    const auto message = sendPrivmsg(target, text);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    if (!isChannelName(target)) {
        (void)ensureWindow(target);
    }
    return ActionResult{{*message}, false};
}

std::expected<ActionResult, ActionError> Session::executeWindow(std::string_view selector) {
    const auto selected = selectWindow(selector);
    if (!selected.has_value()) {
        return std::unexpected(selected.error());
    }
    return ActionResult{{}, false};
}

std::expected<ActionResult, ActionError>
Session::executeQuit(std::optional<std::string_view> reason) {
    const auto message = quit(reason);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, true};
}

std::expected<ActionResult, ActionError>
Session::executeTopic(std::optional<std::string_view> text) {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    const std::string &target = windows_[activeWindowIndex_].target;
    if (!isValidChannel(target)) {
        return std::unexpected(ActionError::InvalidChannel);
    }
    if (!isValidOptionalReason(text)) {
        return std::unexpected(ActionError::InvalidText);
    }
    std::vector<std::string> params{target};
    if (text.has_value()) {
        params.emplace_back(*text);
    }
    return ActionResult{{irc::proto::Message{{}, std::nullopt, "TOPIC", std::move(params)}}, false};
}

std::expected<ActionResult, ActionError>
Session::executeMode(std::optional<std::string_view> target, std::string_view modeSpec,
                     const std::vector<std::string> &args) {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    const std::string_view resolvedTarget =
        target.has_value() ? *target : std::string_view(windows_[activeWindowIndex_].target);
    if (!target.has_value() && !isValidChannel(resolvedTarget)) {
        return std::unexpected(ActionError::InvalidChannel);
    }
    if (!isValidTarget(resolvedTarget)) {
        return std::unexpected(ActionError::InvalidTarget);
    }
    if (!isValidTarget(modeSpec) || !areValidModeArgs(args)) {
        return std::unexpected(ActionError::InvalidText);
    }
    std::vector<std::string> params{std::string(resolvedTarget), std::string(modeSpec)};
    params.insert(params.end(), args.begin(), args.end());
    return ActionResult{{irc::proto::Message{{}, std::nullopt, "MODE", std::move(params)}}, false};
}

std::expected<ActionResult, ActionError> Session::executeNick(std::string_view nick) {
    if (!isActiveState(state_)) {
        return std::unexpected(ActionError::NotRegistered);
    }
    if (!isValidTarget(nick)) {
        return std::unexpected(ActionError::InvalidTarget);
    }
    return ActionResult{{irc::proto::Message{{}, std::nullopt, "NICK", {std::string(nick)}}},
                        false};
}

std::expected<ActionResult, ActionError>
Session::executeNames(std::optional<std::string_view> channel) {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    const std::string_view resolvedChannel =
        channel.has_value() ? *channel : std::string_view(windows_[activeWindowIndex_].target);
    if (!isValidChannel(resolvedChannel)) {
        return std::unexpected(ActionError::InvalidChannel);
    }
    return ActionResult{
        {irc::proto::Message{{}, std::nullopt, "NAMES", {std::string(resolvedChannel)}}}, false};
}

std::expected<ActionResult, ActionError> Session::executeAction(std::string_view text) {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    if (activeWindowIndex_ == 0) {
        return std::unexpected(ActionError::CannotSendToStatus);
    }
    const auto message = sendAction(windows_[activeWindowIndex_].target, text);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, false};
}

std::expected<ActionResult, ActionError> Session::executeCtcp(std::string_view target,
                                                              std::string_view command,
                                                              std::string_view params) const {
    const auto message = sendCtcp(target, command, params);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, false};
}

std::expected<ActionResult, ActionError>
Session::executeWhois(std::string_view nick, std::optional<std::string_view> server) const {
    const auto message = whois(nick, server);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, false};
}

std::expected<ActionResult, ActionError>
Session::executeDisconnect(std::optional<std::string_view> reason) const {
    if (!isActiveState(state_)) {
        return std::unexpected(ActionError::NotRegistered);
    }
    if (state_ == ConnectionState::Registering) {
        return ActionResult{{}, true};
    }
    const auto message = quit(reason);
    if (!message.has_value()) {
        return std::unexpected(mapCommandError(message.error()));
    }
    return ActionResult{{*message}, true};
}

std::expected<ActionResult, ActionError>
Session::executeAway(std::optional<std::string_view> reason) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    if (!isValidOptionalReason(reason)) {
        return std::unexpected(ActionError::InvalidText);
    }
    std::vector<std::string> params;
    if (reason.has_value()) {
        params.emplace_back(*reason);
    }
    return ActionResult{{irc::proto::Message{{}, std::nullopt, "AWAY", std::move(params)}}, false};
}

std::expected<ActionResult, ActionError>
Session::executeList(std::optional<std::string_view> filter) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    if (!isValidOptionalTarget(filter)) {
        return std::unexpected(ActionError::InvalidTarget);
    }
    std::vector<std::string> params;
    if (filter.has_value()) {
        params.emplace_back(*filter);
    }
    return ActionResult{{irc::proto::Message{{}, std::nullopt, "LIST", std::move(params)}}, false};
}

std::expected<ActionResult, ActionError> Session::executeDns(std::string_view target) {
    if (isHostnameOrAddress(target)) {
        return ActionResult{{}, false};
    }
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    if (!isValidTarget(target)) {
        return std::unexpected(ActionError::InvalidTarget);
    }
    pendingDnsNicks_.emplace_back(target);
    return ActionResult{{irc::proto::Message{{}, std::nullopt, "USERHOST", {std::string(target)}}},
                        false};
}

std::expected<ActionResult, ActionError>
Session::executeKick(std::optional<std::string_view> channel, std::string_view nick,
                     std::optional<std::string_view> reason) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    const std::string_view targetChannel =
        channel.has_value() ? *channel : std::string_view(windows_[activeWindowIndex_].target);
    if (!isValidChannel(targetChannel)) {
        return std::unexpected(ActionError::InvalidChannel);
    }
    if (!isValidTarget(nick)) {
        return std::unexpected(ActionError::InvalidTarget);
    }
    if (!isValidOptionalReason(reason)) {
        return std::unexpected(ActionError::InvalidText);
    }
    std::vector<std::string> params{std::string(targetChannel), std::string(nick)};
    if (reason.has_value()) {
        params.emplace_back(*reason);
    }
    return ActionResult{{irc::proto::Message{{}, std::nullopt, "KICK", std::move(params)}}, false};
}

std::expected<ActionResult, ActionError>
Session::executeBan(std::optional<std::string_view> channel, std::string_view target) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    const std::string_view targetChannel =
        channel.has_value() ? *channel : std::string_view(windows_[activeWindowIndex_].target);
    if (!isValidChannel(targetChannel)) {
        return std::unexpected(ActionError::InvalidChannel);
    }
    if (!isValidTarget(target)) {
        return std::unexpected(ActionError::InvalidTarget);
    }
    return ActionResult{
        {irc::proto::Message{
            {}, std::nullopt, "MODE", {std::string(targetChannel), "+b", formatBanMask(target)}}},
        false};
}

std::expected<ActionResult, ActionError>
Session::executeKickBan(std::optional<std::string_view> channel, std::string_view nick,
                        std::optional<std::string_view> reason) const {
    const auto banResult = executeBan(channel, nick);
    if (!banResult.has_value()) {
        return std::unexpected(banResult.error());
    }
    const auto kickResult = executeKick(channel, nick, reason);
    if (!kickResult.has_value()) {
        return std::unexpected(kickResult.error());
    }
    std::vector<irc::proto::Message> outbound = banResult->outbound;
    outbound.insert(outbound.end(), kickResult->outbound.begin(), kickResult->outbound.end());
    return ActionResult{std::move(outbound), false};
}

std::expected<ActionResult, ActionError>
Session::executeVoiceMode(std::optional<std::string_view> channel, std::string_view nick,
                          std::string_view modeSpec) const {
    if (state_ != ConnectionState::Registered) {
        return std::unexpected(ActionError::NotRegistered);
    }
    const std::string_view targetChannel =
        channel.has_value() ? *channel : std::string_view(windows_[activeWindowIndex_].target);
    if (!isValidChannel(targetChannel)) {
        return std::unexpected(ActionError::InvalidChannel);
    }
    if (!isValidTarget(nick)) {
        return std::unexpected(ActionError::InvalidTarget);
    }
    return ActionResult{{irc::proto::Message{{},
                                             std::nullopt,
                                             "MODE",
                                             {std::string(targetChannel), std::string(modeSpec),
                                              std::string(nick)}}},
                        false};
}

}
