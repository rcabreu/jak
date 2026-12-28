#include <irc/core/command.hpp>
#include <irc/core/session.hpp>

#include <array>
#include <charconv>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace irc::core {

namespace {

using ParseResult = std::expected<UserCommand, InputError>;
using CommandParser = ParseResult (*)(std::string_view);

struct CommandEntry {
    std::string_view name;
    CommandParser parser;
};

std::string_view trimLeadingSpaces(std::string_view value) {
    while (!value.empty() && value.front() == ' ') {
        value.remove_prefix(1);
    }
    return value;
}

std::string_view trimSpaces(std::string_view value) {
    value = trimLeadingSpaces(value);
    while (!value.empty() && value.back() == ' ') {
        value.remove_suffix(1);
    }
    return value;
}

std::pair<std::string_view, std::string_view> splitFirstToken(std::string_view value) {
    value = trimLeadingSpaces(value);
    const std::size_t spacePos = value.find(' ');
    if (spacePos == std::string_view::npos) {
        return {value, {}};
    }
    return {value.substr(0, spacePos), trimLeadingSpaces(value.substr(spacePos + 1))};
}

bool isChannelPrefix(char character) { return character == '#' || character == '&'; }

ParseResult parseJoinCommand(std::string_view args) {
    const std::string_view channel = trimSpaces(args);
    if (channel.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return JoinCommand{std::string(channel)};
}

ParseResult parsePartCommand(std::string_view args) {
    const std::string_view trimmed = trimLeadingSpaces(args);
    if (trimmed.empty()) {
        return PartCommand{std::nullopt, std::nullopt};
    }
    if (!isChannelPrefix(trimmed.front())) {
        return PartCommand{std::nullopt, std::string(trimmed)};
    }
    const auto [channel, rest] = splitFirstToken(trimmed);
    const std::optional<std::string> reason =
        rest.empty() ? std::nullopt : std::optional<std::string>(std::string(rest));
    return PartCommand{std::string(channel), reason};
}

ParseResult parseMsgCommand(std::string_view args) {
    const auto [target, text] = splitFirstToken(args);
    if (target.empty() || text.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return MsgCommand{std::string(target), std::string(text)};
}

ParseResult parseWindowCommand(std::string_view args) {
    const std::string_view selector = trimSpaces(args);
    if (selector.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return WindowCommand{std::string(selector)};
}

ParseResult parseQuitCommand(std::string_view args) {
    const std::string_view reason = trimLeadingSpaces(args);
    if (reason.empty()) {
        return QuitCommand{std::nullopt};
    }
    return QuitCommand{std::string(reason)};
}

std::vector<std::string> splitWhitespaceTokens(std::string_view value) {
    std::vector<std::string> tokens;
    value = trimLeadingSpaces(value);
    while (!value.empty()) {
        const auto [token, rest] = splitFirstToken(value);
        tokens.emplace_back(token);
        value = rest;
    }
    return tokens;
}

bool isModePrefix(char character) { return character == '+' || character == '-'; }

ParseResult parseTopicCommand(std::string_view args) {
    const std::string_view text = trimSpaces(args);
    if (text.empty()) {
        return TopicCommand{std::nullopt};
    }
    return TopicCommand{std::string(text)};
}

ParseResult parseModeCommand(std::string_view args) {
    auto tokens = splitWhitespaceTokens(args);
    if (tokens.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    if (isModePrefix(tokens[0].front())) {
        std::vector<std::string> modeArgs(tokens.begin() + 1, tokens.end());
        return ModeCommand{std::nullopt, std::move(tokens[0]), std::move(modeArgs)};
    }
    if (tokens.size() < 2) {
        return std::unexpected(InputError::MissingArgument);
    }
    std::vector<std::string> modeArgs(tokens.begin() + 2, tokens.end());
    return ModeCommand{std::move(tokens[0]), std::move(tokens[1]), std::move(modeArgs)};
}

ParseResult parseNickCommand(std::string_view args) {
    const auto [nick, rest] = splitFirstToken(args);
    if (nick.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return NickCommand{std::string(nick)};
}

ParseResult parseNamesCommand(std::string_view args) {
    const auto [channel, rest] = splitFirstToken(args);
    if (channel.empty()) {
        return NamesCommand{std::nullopt};
    }
    return NamesCommand{std::string(channel)};
}

std::string toAsciiUpper(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (const char character : value) {
        if (character >= 'a' && character <= 'z') {
            result.push_back(static_cast<char>(character - 'a' + 'A'));
        } else {
            result.push_back(character);
        }
    }
    return result;
}

ParseResult parseActionCommand(std::string_view args) {
    const std::string_view text = trimLeadingSpaces(args);
    if (text.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return ActionCommand{std::string(text)};
}

ParseResult parseCtcpCommand(std::string_view args) {
    const auto [target, afterTarget] = splitFirstToken(args);
    const auto [command, params] = splitFirstToken(afterTarget);
    if (target.empty() || command.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return CtcpCommand{std::string(target), toAsciiUpper(command), std::string(params)};
}

ParseResult parseWhoisCommand(std::string_view args) {
    const auto [first, rest] = splitFirstToken(args);
    if (first.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    const std::string_view second = splitFirstToken(rest).first;
    if (second.empty()) {
        return WhoisCommand{std::string(first), std::nullopt};
    }
    return WhoisCommand{std::string(second), std::string(first)};
}

constexpr std::size_t maxCopyLines = 1000;

bool isValidCopyCount(std::size_t count) { return count >= 1 && count <= maxCopyLines; }

std::optional<std::size_t> parseCopyCount(std::string_view text) {
    std::size_t count = 0;
    const auto *end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, count);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return count;
}

ParseResult parseCopyCommand(std::string_view args) {
    const std::string_view trimmed = trimSpaces(args);
    if (trimmed.empty()) {
        return CopyCommand{1};
    }
    const auto count = parseCopyCount(trimmed);
    if (!count.has_value() || !isValidCopyCount(*count)) {
        return std::unexpected(InputError::MissingArgument);
    }
    return CopyCommand{*count};
}

ParseResult parseSlashCommand(std::string_view input) {
    constexpr std::array<CommandEntry, 15> commands{{
        {"join", parseJoinCommand},
        {"part", parsePartCommand},
        {"msg", parseMsgCommand},
        {"window", parseWindowCommand},
        {"win", parseWindowCommand},
        {"quit", parseQuitCommand},
        {"topic", parseTopicCommand},
        {"mode", parseModeCommand},
        {"nick", parseNickCommand},
        {"names", parseNamesCommand},
        {"me", parseActionCommand},
        {"ctcp", parseCtcpCommand},
        {"whois", parseWhoisCommand},
        {"wi", parseWhoisCommand},
        {"copy", parseCopyCommand},
    }};
    const std::string_view body = input.substr(1);
    const std::size_t spacePos = body.find(' ');
    const std::string_view rawName =
        spacePos == std::string_view::npos ? body : body.substr(0, spacePos);
    const std::string_view args =
        spacePos == std::string_view::npos ? std::string_view{} : body.substr(spacePos + 1);
    const std::string lowerName = toAsciiLower(rawName);
    for (const auto &entry : commands) {
        if (entry.name == lowerName) {
            return entry.parser(args);
        }
    }
    return std::unexpected(InputError::UnknownCommand);
}

}

std::expected<UserCommand, InputError> parseUserCommand(std::string_view input) {
    if (trimSpaces(input).empty()) {
        return std::unexpected(InputError::EmptyInput);
    }
    if (input.front() != '/') {
        return SayCommand{std::string(input)};
    }
    return parseSlashCommand(input);
}

}
