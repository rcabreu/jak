#include <irc/proto/ctcp.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace irc::proto {

namespace {

bool isControlChar(char chr) { return chr == '\0' || chr == '\r' || chr == '\n'; }

bool hasControlChar(std::string_view text) { return std::ranges::any_of(text, isControlChar); }

bool isAsciiAlpha(char chr) { return (chr >= 'A' && chr <= 'Z') || (chr >= 'a' && chr <= 'z'); }

bool isAsciiDigit(char chr) { return chr >= '0' && chr <= '9'; }

bool isValidCtcpCommandChar(char chr) { return isAsciiAlpha(chr) || isAsciiDigit(chr); }

char toAsciiUpperChar(char chr) {
    return (chr >= 'a' && chr <= 'z') ? static_cast<char>(chr - 'a' + 'A') : chr;
}

std::string toAsciiUpper(std::string_view text) {
    std::string upper;
    upper.reserve(text.size());
    for (const char chr : text) {
        upper.push_back(toAsciiUpperChar(chr));
    }
    return upper;
}

std::optional<std::string_view> unwrapCtcpBody(std::string_view text) {
    if (text.empty() || text.front() != ctcpDelimiter) {
        return std::nullopt;
    }
    std::string_view body = text.substr(1);
    if (!body.empty() && body.back() == ctcpDelimiter) {
        body.remove_suffix(1);
    }
    if (body.empty() || body.front() == ' ' || hasControlChar(body)) {
        return std::nullopt;
    }
    return body;
}

}

std::optional<CtcpMessage> parseCtcp(std::string_view text) {
    const auto body = unwrapCtcpBody(text);
    if (!body.has_value()) {
        return std::nullopt;
    }
    const std::size_t spacePos = body->find(' ');
    const std::string_view commandView =
        spacePos == std::string_view::npos ? *body : body->substr(0, spacePos);
    const std::string_view paramsView =
        spacePos == std::string_view::npos ? std::string_view{} : body->substr(spacePos + 1);
    if (!std::ranges::all_of(commandView, isValidCtcpCommandChar)) {
        return std::nullopt;
    }
    return CtcpMessage{toAsciiUpper(commandView), std::string(paramsView)};
}

std::string formatCtcp(std::string_view command, std::string_view params) {
    std::string out;
    out.reserve(command.size() + params.size() + (params.empty() ? 2 : 3));
    out.push_back(ctcpDelimiter);
    out += toAsciiUpper(command);
    if (!params.empty()) {
        out.push_back(' ');
        out += params;
    }
    out.push_back(ctcpDelimiter);
    return out;
}

}
