#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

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

struct TopicCommand {
    std::optional<std::string> text;
    bool operator==(const TopicCommand &) const = default;
};

struct ModeCommand {
    std::optional<std::string> target;
    std::string modeSpec;
    std::vector<std::string> args;
    bool operator==(const ModeCommand &) const = default;
};

struct NickCommand {
    std::string nick;
    bool operator==(const NickCommand &) const = default;
};

struct NamesCommand {
    std::optional<std::string> channel;
    bool operator==(const NamesCommand &) const = default;
};

struct ActionCommand {
    std::string text;
    bool operator==(const ActionCommand &) const = default;
};

struct CtcpCommand {
    std::string target;
    std::string command;
    std::string params;
    bool operator==(const CtcpCommand &) const = default;
};

struct WhoisCommand {
    std::string nick;
    std::optional<std::string> server;
    bool operator==(const WhoisCommand &) const = default;
};

struct CopyCommand {
    std::size_t count = 1;
    bool operator==(const CopyCommand &) const = default;
};

using UserCommand = std::variant<SayCommand, JoinCommand, PartCommand, MsgCommand, WindowCommand,
                                 QuitCommand, TopicCommand, ModeCommand, NickCommand, NamesCommand,
                                 ActionCommand, CtcpCommand, WhoisCommand, CopyCommand>;

enum class InputError {
    EmptyInput,
    UnknownCommand,
    MissingArgument,
};

[[nodiscard]] std::expected<UserCommand, InputError> parseUserCommand(std::string_view input);

}
