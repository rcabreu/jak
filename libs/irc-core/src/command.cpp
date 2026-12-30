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

struct ParsedPort {
    std::uint16_t port = 0;
    bool tls = false;
};

std::optional<ParsedPort> parseServerPortToken(std::string_view token) {
    if (token.empty()) {
        return std::nullopt;
    }
    bool tls = false;
    if (token.front() == '+') {
        tls = true;
        token.remove_prefix(1);
    }
    std::uint32_t value = 0;
    const auto *end = token.data() + token.size();
    const auto [ptr, ec] = std::from_chars(token.data(), end, value);
    if (ec != std::errc{} || ptr != end || value < 1 || value > 65535) {
        return std::nullopt;
    }
    return ParsedPort{static_cast<std::uint16_t>(value), tls};
}

ParseResult parseServerWithPortArg(std::string_view host, std::string_view portArg) {
    if (host.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    if (portArg.empty()) {
        return ServerCommand{std::string(host), std::nullopt, false};
    }
    const auto parsed = parseServerPortToken(portArg);
    if (!parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return ServerCommand{std::string(host), parsed->port, parsed->tls};
}

ParseResult parseBracketedHostSpec(std::string_view token, std::string_view portArg) {
    const std::size_t closePos = token.find(']');
    if (closePos == std::string_view::npos || closePos <= 1) {
        return std::unexpected(InputError::MissingArgument);
    }
    const std::string_view host = token.substr(/*pos=*/1, closePos - 1);
    const std::string_view suffix = token.substr(closePos + 1);
    if (suffix.empty()) {
        return parseServerWithPortArg(host, portArg);
    }
    if (!portArg.empty() || suffix.front() != ':') {
        return std::unexpected(InputError::MissingArgument);
    }
    const auto parsed = parseServerPortToken(suffix.substr(/*pos=*/1));
    if (!parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return ServerCommand{std::string(host), parsed->port, parsed->tls};
}

ParseResult parseUnbracketedHostSpec(std::string_view token, std::string_view portArg) {
    const std::size_t firstColon = token.find(':');
    const std::size_t lastColon = token.rfind(':');
    if (firstColon == std::string_view::npos || firstColon != lastColon) {
        return parseServerWithPortArg(token, portArg);
    }
    if (!portArg.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    const std::string_view host = token.substr(/*pos=*/0, firstColon);
    const auto parsed = parseServerPortToken(token.substr(firstColon + 1));
    if (host.empty() || !parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return ServerCommand{std::string(host), parsed->port, parsed->tls};
}

ParseResult parseServerCommand(std::string_view args) {
    const auto [first, rest] = splitFirstToken(args);
    if (first.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    const auto [second, extra] = splitFirstToken(rest);
    if (!extra.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return first.front() == '[' ? parseBracketedHostSpec(first, second)
                                : parseUnbracketedHostSpec(first, second);
}

ParseResult parseDisconnectCommand(std::string_view args) {
    const std::string_view reason = trimLeadingSpaces(args);
    if (reason.empty()) {
        return DisconnectCommand{std::nullopt};
    }
    return DisconnectCommand{std::string(reason)};
}

ParseResult parseAwayCommand(std::string_view args) {
    const std::string_view reason = trimLeadingSpaces(args);
    if (reason.empty()) {
        return AwayCommand{std::nullopt};
    }
    return AwayCommand{std::string(reason)};
}

ParseResult parseBackCommand(std::string_view) { return AwayCommand{std::nullopt}; }

ParseResult parseListCommand(std::string_view args) {
    const auto [filter, rest] = splitFirstToken(args);
    if (filter.empty()) {
        return ListCommand{std::nullopt};
    }
    return ListCommand{std::string(filter)};
}

ParseResult parseDnsCommand(std::string_view args) {
    const auto [target, rest] = splitFirstToken(args);
    if (target.empty()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return DnsCommand{std::string(target)};
}

struct ChannelTargetArgs {
    std::optional<std::string> channel;
    std::string target;
    std::optional<std::string> reason;
};

std::optional<ChannelTargetArgs> parseChannelTargetArgs(std::string_view args) {
    const auto [first, rest] = splitFirstToken(args);
    if (first.empty()) {
        return std::nullopt;
    }
    if (isChannelPrefix(first.front())) {
        const auto [target, reason] = splitFirstToken(rest);
        if (target.empty()) {
            return std::nullopt;
        }
        const std::optional<std::string> optReason =
            reason.empty() ? std::nullopt : std::optional<std::string>(std::string(reason));
        return ChannelTargetArgs{std::string(first), std::string(target), optReason};
    }
    const std::optional<std::string> optReason =
        rest.empty() ? std::nullopt : std::optional<std::string>(std::string(rest));
    return ChannelTargetArgs{std::nullopt, std::string(first), optReason};
}

ParseResult parseKickCommand(std::string_view args) {
    auto parsed = parseChannelTargetArgs(args);
    if (!parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return KickCommand{std::move(parsed->channel), std::move(parsed->target),
                       std::move(parsed->reason)};
}

ParseResult parseBanCommand(std::string_view args) {
    auto parsed = parseChannelTargetArgs(args);
    if (!parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return BanCommand{std::move(parsed->channel), std::move(parsed->target)};
}

ParseResult parseKickBanCommand(std::string_view args) {
    auto parsed = parseChannelTargetArgs(args);
    if (!parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return KickBanCommand{std::move(parsed->channel), std::move(parsed->target),
                          std::move(parsed->reason)};
}

ParseResult parseVoiceCommand(std::string_view args) {
    auto parsed = parseChannelTargetArgs(args);
    if (!parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return VoiceCommand{std::move(parsed->channel), std::move(parsed->target)};
}

ParseResult parseDevoiceCommand(std::string_view args) {
    auto parsed = parseChannelTargetArgs(args);
    if (!parsed.has_value()) {
        return std::unexpected(InputError::MissingArgument);
    }
    return DevoiceCommand{std::move(parsed->channel), std::move(parsed->target)};
}

ParseResult parseSlashCommand(std::string_view input) {
    constexpr std::array<CommandEntry, 26> commands{{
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
        {"server", parseServerCommand},
        {"disconnect", parseDisconnectCommand},
        {"away", parseAwayCommand},
        {"back", parseBackCommand},
        {"list", parseListCommand},
        {"dns", parseDnsCommand},
        {"kick", parseKickCommand},
        {"ban", parseBanCommand},
        {"kb", parseKickBanCommand},
        {"voice", parseVoiceCommand},
        {"devoice", parseDevoiceCommand},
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
