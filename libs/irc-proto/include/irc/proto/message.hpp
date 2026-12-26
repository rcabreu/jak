#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace irc::proto {

struct Tag {
    std::string key;
    std::optional<std::string> value;
    bool operator==(const Tag &) const = default;
};

struct Prefix {
    std::string name;
    std::optional<std::string> user;
    std::optional<std::string> host;
    bool operator==(const Prefix &) const = default;
};

struct Message {
    std::vector<Tag> tags;
    std::optional<Prefix> prefix;
    std::string command;
    std::vector<std::string> params;
    bool operator==(const Message &) const = default;
};

enum class ParseError {
    EmptyMessage,
    InvalidControlChar,
    InvalidTag,
    InvalidPrefix,
    MissingCommand,
    InvalidCommand,
};

enum class SerializeError {
    InvalidTagKey,
    InvalidTagValue,
    InvalidPrefix,
    InvalidCommand,
    InvalidParam,
};

[[nodiscard]] std::expected<Message, ParseError> parseMessage(std::string_view line);
[[nodiscard]] std::expected<std::string, SerializeError> serializeMessage(const Message &message);

}
