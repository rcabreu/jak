#include <irc/proto/message.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace irc::proto {

namespace {

struct EscapeEntry {
    char raw;
    char escaped;
};

constexpr std::array<EscapeEntry, 5> tagEscapes = {{
    {';', ':'},
    {' ', 's'},
    {'\\', '\\'},
    {'\r', 'r'},
    {'\n', 'n'},
}};

bool isControlChar(char chr) { return chr == '\0' || chr == '\r' || chr == '\n'; }

bool hasControlChar(std::string_view text) { return std::ranges::any_of(text, isControlChar); }

bool isAsciiUpper(char chr) { return chr >= 'A' && chr <= 'Z'; }

bool isAsciiLower(char chr) { return chr >= 'a' && chr <= 'z'; }

bool isAsciiAlpha(char chr) { return isAsciiUpper(chr) || isAsciiLower(chr); }

bool isAsciiDigit(char chr) { return chr >= '0' && chr <= '9'; }

char toAsciiUpper(char chr) { return isAsciiLower(chr) ? static_cast<char>(chr - 'a' + 'A') : chr; }

bool isTagKeyChar(char chr) { return isAsciiAlpha(chr) || isAsciiDigit(chr) || chr == '-'; }

bool isTagVendorChar(char chr) { return isTagKeyChar(chr) || chr == '.'; }

bool isValidPrefixChar(char chr) {
    return chr != ' ' && chr != '!' && chr != '@' && !isControlChar(chr);
}

bool isNonEmptyAllOf(std::string_view text, bool (*predicate)(char)) {
    return !text.empty() && std::ranges::all_of(text, predicate);
}

std::string_view stripLineEnding(std::string_view line) {
    if (line.ends_with("\r\n")) {
        line.remove_suffix(2);
    } else if (line.ends_with('\n')) {
        line.remove_suffix(1);
    }
    return line;
}

void skipSpaces(std::string_view &text) {
    while (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
}

std::string_view takeToken(std::string_view &text) {
    const std::size_t spacePos = text.find(' ');
    const std::string_view token = text.substr(0, spacePos);
    if (spacePos == std::string_view::npos) {
        text = {};
    } else {
        text.remove_prefix(spacePos);
    }
    return token;
}

std::expected<std::string_view, ParseError> prepareLine(std::string_view line) {
    line = stripLineEnding(line);
    if (hasControlChar(line)) {
        return std::unexpected(ParseError::InvalidControlChar);
    }
    skipSpaces(line);
    if (line.empty()) {
        return std::unexpected(ParseError::EmptyMessage);
    }
    return line;
}

bool isValidTagKey(std::string_view key) {
    if (!key.empty() && key.front() == '+') {
        key.remove_prefix(1);
    }
    const std::size_t slashPos = key.find('/');
    if (slashPos == std::string_view::npos) {
        return isNonEmptyAllOf(key, /*predicate=*/isTagKeyChar);
    }
    const std::string_view vendor = key.substr(0, slashPos);
    const std::string_view keyName = key.substr(slashPos + 1);
    return isNonEmptyAllOf(vendor, /*predicate=*/isTagVendorChar) &&
           isNonEmptyAllOf(keyName, /*predicate=*/isTagKeyChar);
}

char unescapeTagChar(char escaped) {
    for (const auto &entry : tagEscapes) {
        if (entry.escaped == escaped) {
            return entry.raw;
        }
    }
    return escaped;
}

std::optional<char> escapeTagChar(char raw) {
    for (const auto &entry : tagEscapes) {
        if (entry.raw == raw) {
            return entry.escaped;
        }
    }
    return std::nullopt;
}

std::string unescapeTagValue(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t idx = 0; idx < raw.size(); ++idx) {
        if (raw[idx] != '\\') {
            out.push_back(raw[idx]);
            continue;
        }
        ++idx;
        if (idx < raw.size()) {
            out.push_back(unescapeTagChar(/*escaped=*/raw[idx]));
        }
    }
    return out;
}

void appendEscapedTagValue(std::string &out, std::string_view value) {
    for (const char chr : value) {
        if (const auto escaped = escapeTagChar(chr)) {
            out.push_back('\\');
            out.push_back(*escaped);
        } else {
            out.push_back(chr);
        }
    }
}

std::expected<Tag, ParseError> parseSingleTag(std::string_view entry) {
    const std::size_t eqPos = entry.find('=');
    const std::string_view key = entry.substr(0, eqPos);
    if (!isValidTagKey(key)) {
        return std::unexpected(ParseError::InvalidTag);
    }
    if (eqPos == std::string_view::npos) {
        return Tag{std::string(key), std::nullopt};
    }
    return Tag{std::string(key), unescapeTagValue(/*raw=*/entry.substr(eqPos + 1))};
}

std::expected<std::vector<Tag>, ParseError> parseTags(std::string_view rawTags) {
    if (rawTags.empty()) {
        return std::unexpected(ParseError::InvalidTag);
    }
    std::vector<Tag> tags;
    while (true) {
        const std::size_t semiPos = rawTags.find(';');
        const std::string_view entry = rawTags.substr(0, semiPos);
        auto tag = parseSingleTag(entry);
        if (!tag) {
            return std::unexpected(tag.error());
        }
        tags.push_back(std::move(*tag));
        if (semiPos == std::string_view::npos) {
            break;
        }
        rawTags.remove_prefix(semiPos + 1);
    }
    return tags;
}

std::expected<std::vector<Tag>, ParseError> parseOptionalTags(std::string_view &line) {
    if (line.empty() || line.front() != '@') {
        return std::vector<Tag>{};
    }
    auto tags = parseTags(/*rawTags=*/takeToken(line).substr(1));
    if (tags) {
        skipSpaces(line);
    }
    return tags;
}

bool isValidPrefixPart(std::string_view part) {
    return isNonEmptyAllOf(part, /*predicate=*/isValidPrefixChar);
}

bool isOptionalPrefixPartValid(const std::optional<std::string> &part) {
    return !part.has_value() || isValidPrefixPart(/*part=*/*part);
}

bool isValidPrefix(const Prefix &prefix) {
    return isValidPrefixPart(prefix.name) && isOptionalPrefixPartValid(prefix.user) &&
           isOptionalPrefixPartValid(prefix.host);
}

std::expected<std::optional<std::string>, ParseError> splitPrefixSuffix(std::string_view &raw,
                                                                        char delimiter) {
    const std::size_t pos = raw.find(delimiter);
    if (pos == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view suffix = raw.substr(pos + 1);
    if (!isValidPrefixPart(suffix)) {
        return std::unexpected(ParseError::InvalidPrefix);
    }
    raw = raw.substr(0, pos);
    return std::string(suffix);
}

std::expected<Prefix, ParseError> parsePrefix(std::string_view raw) {
    auto host = splitPrefixSuffix(raw, /*delimiter=*/'@');
    if (!host) {
        return std::unexpected(host.error());
    }
    auto user = splitPrefixSuffix(raw, /*delimiter=*/'!');
    if (!user) {
        return std::unexpected(user.error());
    }
    if (!isValidPrefixPart(raw)) {
        return std::unexpected(ParseError::InvalidPrefix);
    }
    return Prefix{std::string(raw), std::move(*user), std::move(*host)};
}

std::expected<std::optional<Prefix>, ParseError> parseOptionalPrefix(std::string_view &line) {
    if (line.empty() || line.front() != ':') {
        return std::nullopt;
    }
    auto prefix = parsePrefix(/*raw=*/takeToken(line).substr(1));
    if (!prefix) {
        return std::unexpected(prefix.error());
    }
    skipSpaces(line);
    return std::move(*prefix);
}

std::optional<std::string> normalizeCommand(std::string_view command) {
    if (isNonEmptyAllOf(command, /*predicate=*/isAsciiAlpha)) {
        std::string upper;
        upper.reserve(command.size());
        for (const char chr : command) {
            upper.push_back(toAsciiUpper(chr));
        }
        return upper;
    }
    if (command.size() == 3 && std::ranges::all_of(command, isAsciiDigit)) {
        return std::string(command);
    }
    return std::nullopt;
}

std::expected<std::string, ParseError> parseCommand(std::string_view &line) {
    if (line.empty()) {
        return std::unexpected(ParseError::MissingCommand);
    }
    auto command = normalizeCommand(/*command=*/takeToken(line));
    if (!command) {
        return std::unexpected(ParseError::InvalidCommand);
    }
    return std::move(*command);
}

std::vector<std::string> parseParams(std::string_view rest) {
    std::vector<std::string> params;
    while (true) {
        skipSpaces(rest);
        if (rest.empty()) {
            break;
        }
        if (rest.front() == ':') {
            rest.remove_prefix(1);
            params.emplace_back(rest);
            break;
        }
        params.emplace_back(takeToken(rest));
    }
    return params;
}

std::optional<SerializeError> appendTag(std::string &out, const Tag &tag) {
    if (!isValidTagKey(tag.key)) {
        return SerializeError::InvalidTagKey;
    }
    out += tag.key;
    if (!tag.value.has_value()) {
        return std::nullopt;
    }
    if (tag.value->find('\0') != std::string::npos) {
        return SerializeError::InvalidTagValue;
    }
    out.push_back('=');
    appendEscapedTagValue(out, /*value=*/*tag.value);
    return std::nullopt;
}

std::optional<SerializeError> appendTags(std::string &out, const std::vector<Tag> &tags) {
    if (tags.empty()) {
        return std::nullopt;
    }
    out.push_back('@');
    for (std::size_t idx = 0; idx < tags.size(); ++idx) {
        if (idx > 0) {
            out.push_back(';');
        }
        if (const auto err = appendTag(out, /*tag=*/tags[idx])) {
            return err;
        }
    }
    out.push_back(' ');
    return std::nullopt;
}

std::optional<SerializeError> appendPrefix(std::string &out, const std::optional<Prefix> &prefix) {
    if (!prefix.has_value()) {
        return std::nullopt;
    }
    if (!isValidPrefix(/*prefix=*/*prefix)) {
        return SerializeError::InvalidPrefix;
    }
    out.push_back(':');
    out += prefix->name;
    if (prefix->user.has_value()) {
        out.push_back('!');
        out += *prefix->user;
    }
    if (prefix->host.has_value()) {
        out.push_back('@');
        out += *prefix->host;
    }
    out.push_back(' ');
    return std::nullopt;
}

bool isValidMiddleParam(std::string_view param) {
    if (param.empty() || param.front() == ':') {
        return false;
    }
    return std::ranges::none_of(param, [](char chr) { return chr == ' ' || isControlChar(chr); });
}

bool needsTrailingColon(std::string_view param) {
    return param.empty() || param.front() == ':' || param.find(' ') != std::string_view::npos;
}

std::optional<SerializeError> appendParam(std::string &out, std::string_view param, bool isLast) {
    if (!isLast) {
        if (!isValidMiddleParam(param)) {
            return SerializeError::InvalidParam;
        }
        out.push_back(' ');
        out += param;
        return std::nullopt;
    }
    if (hasControlChar(param)) {
        return SerializeError::InvalidParam;
    }
    out.push_back(' ');
    if (needsTrailingColon(param)) {
        out.push_back(':');
    }
    out += param;
    return std::nullopt;
}

std::optional<SerializeError> appendParams(std::string &out,
                                           const std::vector<std::string> &params) {
    for (std::size_t idx = 0; idx < params.size(); ++idx) {
        const bool isLast = idx + 1 == params.size();
        if (const auto err = appendParam(out, /*param=*/params[idx], isLast)) {
            return err;
        }
    }
    return std::nullopt;
}

}

std::expected<Message, ParseError> parseMessage(std::string_view line) {
    auto prepared = prepareLine(line);
    if (!prepared) {
        return std::unexpected(prepared.error());
    }
    std::string_view rest = *prepared;

    auto tags = parseOptionalTags(rest);
    if (!tags) {
        return std::unexpected(tags.error());
    }
    auto prefix = parseOptionalPrefix(rest);
    if (!prefix) {
        return std::unexpected(prefix.error());
    }
    auto command = parseCommand(rest);
    if (!command) {
        return std::unexpected(command.error());
    }

    return Message{
        std::move(*tags),
        std::move(*prefix),
        std::move(*command),
        parseParams(rest),
    };
}

std::expected<std::string, SerializeError> serializeMessage(const Message &message) {
    std::string out;
    if (const auto err = appendTags(out, message.tags)) {
        return std::unexpected(*err);
    }
    if (const auto err = appendPrefix(out, message.prefix)) {
        return std::unexpected(*err);
    }
    const auto command = normalizeCommand(message.command);
    if (!command.has_value()) {
        return std::unexpected(SerializeError::InvalidCommand);
    }
    out += *command;
    if (const auto err = appendParams(out, message.params)) {
        return std::unexpected(*err);
    }
    out += "\r\n";
    return out;
}

}
