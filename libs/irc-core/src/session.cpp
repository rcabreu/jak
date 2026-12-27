#include <irc/core/command.hpp>
#include <irc/core/session.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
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

std::string formatPartText(std::string_view sender, std::string_view channel,
                           std::optional<std::string_view> reason) {
    std::string text = std::string(sender) + " has left " + std::string(channel);
    if (reason.has_value()) {
        text += " (" + std::string(*reason) + ")";
    }
    return text;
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

Session::Session(Identity identity) : identity_(std::move(identity)) { resetWindows(); }

ConnectionState Session::state() const { return state_; }

const Identity &Session::identity() const { return identity_; }

const std::string &Session::serverName() const { return serverName_; }

bool Session::isJoined(std::string_view channel) const {
    return std::ranges::any_of(joinedChannels_, [channel](const std::string &joined) {
        return equalsAsciiIgnoreCase(joined, channel);
    });
}

std::vector<std::string> Session::channels() const { return joinedChannels_; }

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
        result.push_back(
            WindowInfo{index + 1, windows_[index].target, windows_[index].hasActivity});
    }
    return result;
}

WindowInfo Session::activeWindow() const {
    const WindowSlot &slot = windows_[activeWindowIndex_];
    return WindowInfo{activeWindowIndex_ + 1, slot.target, slot.hasActivity};
}

std::vector<irc::proto::Message> Session::onConnected() {
    state_ = ConnectionState::Registering;
    serverName_.clear();
    joinedChannels_.clear();
    buffers_.clear();
    resetWindows();
    return {
        irc::proto::Message{{}, std::nullopt, "NICK", {identity_.nick}},
        irc::proto::Message{
            {}, std::nullopt, "USER", {identity_.user, "0", "*", identity_.realName}},
    };
}

std::vector<irc::proto::Message> Session::onMessage(const irc::proto::Message &message) {
    if (!isActiveState(state_)) {
        return {};
    }
    if (message.command == "PING") {
        return {makePong(message)};
    }
    handleSessionEvent(message);
    return {};
}

void Session::onDisconnected() {
    state_ = ConnectionState::Disconnected;
    joinedChannels_.clear();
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

std::expected<void, ActionError> Session::selectWindow(std::string_view selector) {
    const auto index = resolveWindowIndex(selector);
    if (!index.has_value()) {
        return std::unexpected(ActionError::WindowNotFound);
    }
    activateWindow(*index);
    return {};
}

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
        },
        *parsed);
}

void Session::resetWindows() {
    windows_ = {WindowSlot{std::string(statusTarget), false}};
    activeWindowIndex_ = 0;
}

void Session::handleSessionEvent(const irc::proto::Message &message) {
    if (message.command == "001") {
        handleWelcome(message);
    } else if (message.command == "JOIN") {
        handleJoin(message);
    } else if (message.command == "PART") {
        handlePart(message);
    } else if (message.command == "PRIVMSG") {
        handlePrivmsg(message);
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
    appendToBuffer(channel, BufferEntry{EntryKind::Join, sender, channel});
}

void Session::handlePart(const irc::proto::Message &message) {
    if (message.params.empty()) {
        return;
    }
    const std::string &channel = message.params[0];
    const std::string sender(senderView(message.prefix));
    std::optional<std::string_view> reason;
    if (message.params.size() >= 2 && !message.params[1].empty()) {
        reason = message.params[1];
    }
    appendToBuffer(channel,
                   BufferEntry{EntryKind::System, sender, formatPartText(sender, channel, reason)});
    if (equalsAsciiIgnoreCase(sender, identity_.nick)) {
        removeJoinedChannel(channel);
        removeWindow(channel);
    }
}

void Session::handlePrivmsg(const irc::proto::Message &message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string &target = message.params[0];
    const std::string &text = message.params[1];
    const std::string sender(senderView(message.prefix));
    const std::string_view bufferTarget = resolvePrivmsgTarget(target, message.prefix);
    appendToBuffer(bufferTarget, BufferEntry{EntryKind::Message, sender, text});
    updatePrivmsgWindow(target, bufferTarget);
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
    windows_.push_back(WindowSlot{std::string(target), false});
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
    buffers_[toAsciiLower(target)].append(std::move(entry));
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

}
