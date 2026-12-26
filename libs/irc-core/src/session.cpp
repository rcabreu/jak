#include <irc/core/session.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace irc::core {

namespace {

constexpr std::array<char, 6> forbiddenChannelChars{' ', ',', '\r', '\n', '\0', '\x07'};
constexpr std::array<char, 4> forbiddenTargetChars{' ', '\r', '\n', '\0'};
constexpr std::array<char, 3> forbiddenTextChars{'\r', '\n', '\0'};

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

bool isActiveState(ConnectionState state) {
    return state == ConnectionState::Registering || state == ConnectionState::Registered;
}

irc::proto::Message makePong(const irc::proto::Message &ping) {
    return irc::proto::Message{{}, std::nullopt, "PONG", ping.params};
}

std::string_view senderView(const std::optional<irc::proto::Prefix> &prefix) {
    return prefix.has_value() ? std::string_view(prefix->name) : std::string_view{};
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

Session::Session(Identity identity) : identity_(std::move(identity)) {}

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

std::vector<irc::proto::Message> Session::onConnected() {
    state_ = ConnectionState::Registering;
    serverName_.clear();
    joinedChannels_.clear();
    buffers_.clear();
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

void Session::handleSessionEvent(const irc::proto::Message &message) {
    if (message.command == "001") {
        handleWelcome(message);
        return;
    }
    if (message.command == "JOIN") {
        handleJoin(message);
        return;
    }
    if (message.command == "PRIVMSG") {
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
        appendToBuffer(/*target=*/"status", BufferEntry{EntryKind::System, serverName_, params[1]});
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
    }
    appendToBuffer(channel, BufferEntry{EntryKind::Join, sender, channel});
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
}

void Session::recordJoinedChannel(const std::string &channel) {
    if (!isJoined(channel)) {
        joinedChannels_.push_back(channel);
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
        return sender.empty() ? std::string_view("status") : sender;
    }
    return target;
}

}
