#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace irc::core {

struct SayCommand {
    std::string text;
    bool operator==(const SayCommand &) const = default;
};

struct JoinCommand {
    std::string channel;
    bool operator==(const JoinCommand &) const = default;
};

struct PartCommand {
    std::optional<std::string> channel;
    std::optional<std::string> reason;
    bool operator==(const PartCommand &) const = default;
};

struct MsgCommand {
    std::string target;
    std::string text;
    bool operator==(const MsgCommand &) const = default;
};

struct WindowCommand {
    std::string selector;
    bool operator==(const WindowCommand &) const = default;
};

struct QuitCommand {
    std::optional<std::string> reason;
    bool operator==(const QuitCommand &) const = default;
};

using UserCommand =
    std::variant<SayCommand, JoinCommand, PartCommand, MsgCommand, WindowCommand, QuitCommand>;

enum class InputError {
    EmptyInput,
    UnknownCommand,
    MissingArgument,
};

[[nodiscard]] std::expected<UserCommand, InputError> parseUserCommand(std::string_view input);

}
