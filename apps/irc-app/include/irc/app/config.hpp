#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <irc/app/client.hpp>
#include <irc/core/buffer.hpp>
#include <irc/tui/theme.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace irc::app {

enum class ConfigError {
    FileNotFound,
    ParseError,
    InvalidValue,
};

struct ConfigDiagnostic {
    ConfigError error;
    std::string message;
    bool operator==(const ConfigDiagnostic &) const = default;
};

struct AppConfig {
    ConnectConfig connection;
    std::vector<std::string> autoJoin;
    std::size_t scrollbackLimit = irc::core::TextBuffer::defaultMaxEntries;
    irc::tui::Theme theme = irc::tui::defaultBitchxTheme();
};

[[nodiscard]] std::expected<AppConfig, ConfigDiagnostic> parseConfigToml(std::string_view tomlText);

[[nodiscard]] std::expected<AppConfig, ConfigDiagnostic>
loadConfigFile(const std::filesystem::path &path);

}
