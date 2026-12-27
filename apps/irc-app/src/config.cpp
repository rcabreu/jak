#include <irc/app/config.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

namespace irc::app {
namespace {

using ParseStatus = std::expected<void, ConfigDiagnostic>;
using ColorMember = irc::tui::ThemeColor irc::tui::Theme::*;

constexpr std::uint16_t defaultPlainPort = 6667;
constexpr std::uint16_t defaultTlsPort = 6697;
constexpr std::int64_t minPort = 1;
constexpr std::int64_t maxPort = 65535;
constexpr std::int64_t minScrollback = 1;
constexpr std::int64_t maxScrollback = 100000;

struct StringField {
    std::string_view key;
    std::string *target;
};

struct ColorSlot {
    std::string_view key;
    ColorMember member;
};

ParseStatus invalidValue(std::string message) {
    return std::unexpected(ConfigDiagnostic{ConfigError::InvalidValue, std::move(message)});
}

std::expected<toml::table, ConfigDiagnostic> parseTomlTable(std::string_view tomlText) {
    try {
        return toml::parse(tomlText);
    } catch (const toml::parse_error &err) {
        return std::unexpected(
            ConfigDiagnostic{ConfigError::ParseError, std::string(err.description())});
    }
}

std::expected<const toml::table *, ConfigDiagnostic> optionalTable(const toml::table &parent,
                                                                   std::string_view key) {
    const toml::node *node = parent.get(key);
    if (node == nullptr) {
        return nullptr;
    }
    const toml::table *table = node->as_table();
    if (table == nullptr) {
        return std::unexpected(ConfigDiagnostic{ConfigError::InvalidValue,
                                                "Expected table for [" + std::string(key) + "]"});
    }
    return table;
}

ParseStatus readOptionalString(const toml::table &table, std::string_view key, std::string &out) {
    const toml::node *node = table.get(key);
    if (node == nullptr) {
        return {};
    }
    const auto *value = node->as_string();
    if (value == nullptr) {
        return invalidValue("Expected string for key '" + std::string(key) + "'");
    }
    out = value->get();
    return {};
}

ParseStatus readStringFields(const toml::table &table, std::initializer_list<StringField> fields) {
    for (const auto &field : fields) {
        if (auto status = readOptionalString(table, field.key, *field.target);
            !status.has_value()) {
            return status;
        }
    }
    return {};
}

ParseStatus readOptionalBool(const toml::table &table, std::string_view key, bool &out) {
    const toml::node *node = table.get(key);
    if (node == nullptr) {
        return {};
    }
    const auto *value = node->as_boolean();
    if (value == nullptr) {
        return invalidValue("Expected boolean for key '" + std::string(key) + "'");
    }
    out = value->get();
    return {};
}

std::expected<std::optional<std::int64_t>, ConfigDiagnostic>
readOptionalIntRange(const toml::table &table, std::string_view key, std::int64_t minValue,
                     std::int64_t maxValue) {
    const toml::node *node = table.get(key);
    if (node == nullptr) {
        return std::nullopt;
    }
    const auto *value = node->as_integer();
    if (value == nullptr) {
        return std::unexpected(ConfigDiagnostic{
            ConfigError::InvalidValue, "Expected integer for key '" + std::string(key) + "'"});
    }
    const std::int64_t number = value->get();
    if (number < minValue || number > maxValue) {
        return std::unexpected(ConfigDiagnostic{
            ConfigError::InvalidValue, "Out-of-range value for key '" + std::string(key) + "'"});
    }
    return number;
}

ParseStatus readOptionalStringArray(const toml::table &table, std::string_view key,
                                    std::vector<std::string> &out) {
    const toml::node *node = table.get(key);
    if (node == nullptr) {
        return {};
    }
    const auto *array = node->as_array();
    if (array == nullptr) {
        return invalidValue("Expected array for key '" + std::string(key) + "'");
    }
    std::vector<std::string> values;
    values.reserve(array->size());
    for (const toml::node &element : *array) {
        const auto *str = element.as_string();
        if (str == nullptr) {
            return invalidValue("Expected string element in '" + std::string(key) + "'");
        }
        values.push_back(str->get());
    }
    out = std::move(values);
    return {};
}

ParseStatus parseServerSection(const toml::table &root, AppConfig &config, bool &portExplicit) {
    const auto table = optionalTable(root, /*key=*/"server");
    if (!table.has_value()) {
        return std::unexpected(table.error());
    }
    if (*table == nullptr) {
        return {};
    }
    if (auto status = readOptionalString(**table, /*key=*/"host", config.connection.host);
        !status.has_value()) {
        return status;
    }
    const auto port = readOptionalIntRange(**table, /*key=*/"port", minPort, maxPort);
    if (!port.has_value()) {
        return std::unexpected(port.error());
    }
    if (port->has_value()) {
        config.connection.port = static_cast<std::uint16_t>(**port);
        portExplicit = true;
    }
    return readOptionalStringArray(**table, /*key=*/"auto_join", config.autoJoin);
}

ParseStatus parseIdentitySection(const toml::table &root, AppConfig &config) {
    const auto table = optionalTable(root, /*key=*/"identity");
    if (!table.has_value()) {
        return std::unexpected(table.error());
    }
    if (*table == nullptr) {
        return {};
    }
    return readStringFields(**table, {
                                         {"nick", &config.connection.identity.nick},
                                         {"user", &config.connection.identity.user},
                                         {"real_name", &config.connection.identity.realName},
                                     });
}

ParseStatus parseTlsSection(const toml::table &root, AppConfig &config) {
    const auto table = optionalTable(root, /*key=*/"tls");
    if (!table.has_value()) {
        return std::unexpected(table.error());
    }
    if (*table == nullptr) {
        return {};
    }
    if (auto status = readOptionalBool(**table, /*key=*/"enabled", config.connection.tls.enabled);
        !status.has_value()) {
        return status;
    }
    if (auto status =
            readOptionalBool(**table, /*key=*/"verify_peer", config.connection.tls.verifyPeer);
        !status.has_value()) {
        return status;
    }
    return readStringFields(**table, {
                                         {"ca_cert_file", &config.connection.tls.caCertFile},
                                         {"ca_cert_pem", &config.connection.tls.caCertPem},
                                         {"server_name", &config.connection.tls.serverName},
                                     });
}

ParseStatus parseSaslSection(const toml::table &root, AppConfig &config) {
    const auto table = optionalTable(root, /*key=*/"sasl");
    if (!table.has_value()) {
        return std::unexpected(table.error());
    }
    if (*table == nullptr) {
        return {};
    }
    irc::core::SaslCredentials credentials{};
    if (auto status = readStringFields(**table,
                                       {
                                           {"username", &credentials.username},
                                           {"password", &credentials.password},
                                           {"authzid", &credentials.authzid},
                                       });
        !status.has_value()) {
        return status;
    }
    if (credentials.username.empty() || credentials.password.empty()) {
        return invalidValue("sasl.username and sasl.password must not be empty");
    }
    config.connection.sasl = std::move(credentials);
    return {};
}

std::optional<ColorMember> findColorSlot(std::string_view key) {
    constexpr std::array<ColorSlot, 11> slots{{
        {"background", &irc::tui::Theme::background},
        {"text", &irc::tui::Theme::text},
        {"system_text", &irc::tui::Theme::systemText},
        {"accent", &irc::tui::Theme::accent},
        {"sender", &irc::tui::Theme::sender},
        {"bar_background", &irc::tui::Theme::barBackground},
        {"bar_accent", &irc::tui::Theme::barAccent},
        {"bar_text", &irc::tui::Theme::barText},
        {"input_background", &irc::tui::Theme::inputBackground},
        {"input_accent", &irc::tui::Theme::inputAccent},
        {"input_text", &irc::tui::Theme::inputText},
    }};
    for (const auto &slot : slots) {
        if (slot.key == key) {
            return slot.member;
        }
    }
    return std::nullopt;
}

ParseStatus applyColorOverride(std::string_view key, const toml::node &node,
                               irc::tui::Theme &theme) {
    const auto member = findColorSlot(key);
    if (!member.has_value()) {
        return invalidValue("Unknown ui.colors key '" + std::string(key) + "'");
    }
    const auto *value = node.as_string();
    if (value == nullptr) {
        return invalidValue("Expected string for ui.colors." + std::string(key));
    }
    const auto parsed = irc::tui::parseThemeColor(value->get());
    if (!parsed.has_value()) {
        return invalidValue("Unknown theme color '" + value->get() + "'");
    }
    theme.*(*member) = *parsed;
    return {};
}

ParseStatus parseUiColors(const toml::table &uiTable, irc::tui::Theme &theme) {
    const auto table = optionalTable(uiTable, /*key=*/"colors");
    if (!table.has_value()) {
        return std::unexpected(table.error());
    }
    if (*table == nullptr) {
        return {};
    }
    for (const auto &[key, node] : **table) {
        if (auto status = applyColorOverride(key.str(), node, theme); !status.has_value()) {
            return status;
        }
    }
    return {};
}

ParseStatus parseUiTheme(const toml::table &uiTable, irc::tui::Theme &theme) {
    const toml::node *node = uiTable.get("theme");
    if (node == nullptr) {
        return {};
    }
    const auto *value = node->as_string();
    if (value == nullptr) {
        return invalidValue("Expected string for key 'theme'");
    }
    const auto resolved = irc::tui::themeByName(value->get());
    if (!resolved.has_value()) {
        return invalidValue("Unknown theme '" + value->get() + "'");
    }
    theme = *resolved;
    return {};
}

ParseStatus parseUiScrollback(const toml::table &uiTable, std::size_t &scrollbackLimit) {
    const auto scrollback =
        readOptionalIntRange(uiTable, /*key=*/"scrollback", minScrollback, maxScrollback);
    if (!scrollback.has_value()) {
        return std::unexpected(scrollback.error());
    }
    if (scrollback->has_value()) {
        scrollbackLimit = static_cast<std::size_t>(**scrollback);
    }
    return {};
}

ParseStatus parseUiSection(const toml::table &root, AppConfig &config) {
    const auto table = optionalTable(root, /*key=*/"ui");
    if (!table.has_value()) {
        return std::unexpected(table.error());
    }
    if (*table == nullptr) {
        return {};
    }
    if (auto status = parseUiTheme(**table, config.theme); !status.has_value()) {
        return status;
    }
    if (auto status = parseUiScrollback(**table, config.scrollbackLimit); !status.has_value()) {
        return status;
    }
    return parseUiColors(**table, config.theme);
}

ParseStatus parseConnectionSections(const toml::table &root, AppConfig &config,
                                    bool &portExplicit) {
    if (auto status = parseServerSection(root, config, portExplicit); !status.has_value()) {
        return status;
    }
    if (auto status = parseIdentitySection(root, config); !status.has_value()) {
        return status;
    }
    if (auto status = parseTlsSection(root, config); !status.has_value()) {
        return status;
    }
    return parseSaslSection(root, config);
}

}

std::expected<AppConfig, ConfigDiagnostic> parseConfigToml(std::string_view tomlText) {
    const auto root = parseTomlTable(tomlText);
    if (!root.has_value()) {
        return std::unexpected(root.error());
    }

    AppConfig config;
    bool portExplicit = false;
    if (auto status = parseConnectionSections(*root, config, portExplicit); !status.has_value()) {
        return std::unexpected(status.error());
    }
    if (auto status = parseUiSection(*root, config); !status.has_value()) {
        return std::unexpected(status.error());
    }

    if (!portExplicit) {
        config.connection.port = config.connection.tls.enabled ? defaultTlsPort : defaultPlainPort;
    }
    config.connection.scrollbackLimit = config.scrollbackLimit;
    config.connection.theme = config.theme;
    config.connection.autoJoin = config.autoJoin;
    return config;
}

std::expected<AppConfig, ConfigDiagnostic> loadConfigFile(const std::filesystem::path &path) {
    std::error_code statusError;
    if (!std::filesystem::is_regular_file(path, statusError)) {
        return std::unexpected(
            ConfigDiagnostic{ConfigError::FileNotFound, "Config file not found: " + path.string()});
    }
    std::ifstream input(path, std::ios::in | std::ios::binary);
    if (!input.is_open()) {
        return std::unexpected(ConfigDiagnostic{ConfigError::FileNotFound,
                                                "Could not open config file: " + path.string()});
    }
    std::string content;
    std::string line;
    while (std::getline(input, line)) {
        content.append(line);
        content.push_back('\n');
    }
    if (input.bad()) {
        return std::unexpected(ConfigDiagnostic{ConfigError::FileNotFound,
                                                "Failed reading config file: " + path.string()});
    }
    return parseConfigToml(content);
}

}
