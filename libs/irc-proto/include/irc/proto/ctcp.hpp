#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace irc::proto {

inline constexpr char ctcpDelimiter = '\x01';

struct CtcpMessage {
    std::string command;
    std::string params;
    bool operator==(const CtcpMessage &) const = default;
};

[[nodiscard]] std::optional<CtcpMessage> parseCtcp(std::string_view text);
[[nodiscard]] std::string formatCtcp(std::string_view command, std::string_view params = "");

}
