#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <irc/app/client.hpp>
#include <irc/app/config.hpp>
#include <irc/tui/controller.hpp>

namespace irc::app {

struct CliOptions {
    bool showHelp = false;
    bool showVersion = false;
    std::optional<std::string> configPath;
    std::optional<std::string> host;
    std::optional<std::uint16_t> port;
    std::optional<bool> tlsEnabled;
    std::optional<bool> tlsVerifyPeer;
    std::optional<std::string> caCertFile;
    std::optional<std::string> serverName;
    std::optional<std::string> nick;
    std::optional<std::string> user;
    std::optional<std::string> realName;
    std::optional<std::string> saslUser;
    std::optional<std::string> saslPass;
    std::vector<std::string> autoJoin;
    std::optional<std::string> themeName;
    std::optional<std::size_t> scrollbackLimit;
    bool operator==(const CliOptions &) const = default;
};

struct CliError {
    std::string message;
    bool operator==(const CliError &) const = default;
};

[[nodiscard]] std::expected<CliOptions, CliError>
parseCliArgs(std::span<const std::string_view> args);

[[nodiscard]] std::expected<AppConfig, CliError>
resolveAppConfig(const CliOptions &options,
                 const std::optional<std::filesystem::path> &jakrcPath = std::nullopt);

using ClipboardWriter = std::function<bool(std::string_view text)>;

[[nodiscard]] std::string cliUsageText();

[[nodiscard]] std::string joinRecentLines(const std::vector<std::string> &lines, std::size_t count);

[[nodiscard]] bool copyToSystemClipboard(std::string_view text);

[[nodiscard]] bool
dispatchUiAction(IrcClient &client, const irc::tui::UiAction &action,
                 ClipboardWriter copyWriter = {},
                 const std::optional<std::filesystem::path> &jakrcPath = std::nullopt);

}
