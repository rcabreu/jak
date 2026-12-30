#include <irc/app/jakrc.hpp>

#include <array>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <irc/core/session.hpp>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace irc::app {
namespace {

using ParseStatus = std::expected<void, ConfigDiagnostic>;

constexpr std::uint32_t minPort = 1;
constexpr std::uint32_t maxPort = 65535;
constexpr mode_t jakrcFileMode = 0600;
constexpr std::string_view yamlLeadingChars = " -?";
constexpr std::string_view yamlSpecialChars = ":#\"'\\\n\r\t[]{},&*!|>%@`";

struct FdGuard {
    int fd = -1;
    ~FdGuard() { closeNow(); }
    void closeNow() {
        if (fd >= 0) {
            (void)::close(fd);
            fd = -1;
        }
    }
};

ConfigDiagnostic parseError(std::string message) {
    return ConfigDiagnostic{ConfigError::ParseError, std::move(message)};
}

ConfigDiagnostic invalidValue(std::string message) {
    return ConfigDiagnostic{ConfigError::InvalidValue, std::move(message)};
}

bool isHorizontalSpace(char chr) { return chr == ' ' || chr == '\t'; }

std::string_view trimWhitespace(std::string_view value) {
    while (!value.empty() && isHorizontalSpace(value.front())) {
        value.remove_prefix(/*n=*/1);
    }
    while (!value.empty() && (isHorizontalSpace(value.back()) || value.back() == '\r')) {
        value.remove_suffix(/*n=*/1);
    }
    return value;
}

bool isTrailingCommentOrEmpty(std::string_view rest) {
    const std::string_view trimmed = trimWhitespace(rest);
    if (trimmed.empty()) {
        return true;
    }
    return !rest.empty() && isHorizontalSpace(rest.front()) && trimmed.front() == '#';
}

std::expected<char, ConfigDiagnostic> decodeDoubleQuotedEscape(char escaped) {
    constexpr std::array<std::pair<char, char>, 6> escapes{{
        {'"', '"'},
        {'\\', '\\'},
        {'/', '/'},
        {'n', '\n'},
        {'r', '\r'},
        {'t', '\t'},
    }};
    for (const auto &[token, decoded] : escapes) {
        if (token == escaped) {
            return decoded;
        }
    }
    return std::unexpected(parseError(/*message=*/"Unsupported escape sequence in jakrc"));
}

std::expected<std::string, ConfigDiagnostic> parseDoubleQuoted(std::string_view value) {
    std::string result;
    for (std::size_t i = 1; i < value.size(); ++i) {
        if (value[i] == '"') {
            if (!isTrailingCommentOrEmpty(value.substr(/*pos=*/i + 1))) {
                return std::unexpected(parseError(/*message=*/"Unexpected characters after quote"));
            }
            return result;
        }
        if (value[i] == '\\') {
            if (i + 1 >= value.size()) {
                break;
            }
            const auto decoded = decodeDoubleQuotedEscape(value[++i]);
            if (!decoded.has_value()) {
                return std::unexpected(decoded.error());
            }
            result.push_back(*decoded);
            continue;
        }
        result.push_back(value[i]);
    }
    return std::unexpected(parseError(/*message=*/"Unterminated double-quoted string"));
}

std::expected<std::string, ConfigDiagnostic> parseSingleQuoted(std::string_view value) {
    std::string result;
    for (std::size_t i = 1; i < value.size(); ++i) {
        if (value[i] == '\'') {
            if (i + 1 < value.size() && value[i + 1] == '\'') {
                result.push_back('\'');
                ++i;
                continue;
            }
            if (!isTrailingCommentOrEmpty(value.substr(/*pos=*/i + 1))) {
                return std::unexpected(parseError(/*message=*/"Unexpected characters after quote"));
            }
            return result;
        }
        result.push_back(value[i]);
    }
    return std::unexpected(parseError(/*message=*/"Unterminated single-quoted string"));
}

std::string stripInlineComment(std::string_view value) {
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '#' && (i == 0 || isHorizontalSpace(value[i - 1]))) {
            return std::string(trimWhitespace(value.substr(/*pos=*/0, i)));
        }
    }
    return std::string(trimWhitespace(value));
}

std::expected<std::string, ConfigDiagnostic> parseYamlScalar(std::string_view rawValue) {
    const std::string_view trimmed = trimWhitespace(rawValue);
    if (trimmed.empty()) {
        return std::string{};
    }
    if (trimmed.front() == '"') {
        return parseDoubleQuoted(trimmed);
    }
    if (trimmed.front() == '\'') {
        return parseSingleQuoted(trimmed);
    }
    return stripInlineComment(trimmed);
}

ParseStatus applyPortField(std::string_view value, JakrcConfig &config) {
    std::uint32_t parsed = 0;
    const auto *end = value.data() + value.size();
    const auto [ptr, ec] = std::from_chars(value.data(), end, parsed);
    if (ec != std::errc{} || ptr != end || parsed < minPort || parsed > maxPort) {
        return std::unexpected(invalidValue("Invalid port in jakrc: " + std::string(value)));
    }
    config.port = static_cast<std::uint16_t>(parsed);
    return {};
}

ParseStatus applyTlsField(std::string_view value, JakrcConfig &config) {
    const std::string lower = irc::core::toAsciiLower(value);
    if (lower == "true") {
        config.tls = true;
        return {};
    }
    if (lower == "false") {
        config.tls = false;
        return {};
    }
    return std::unexpected(invalidValue("Invalid boolean for tls: " + std::string(value)));
}

ParseStatus applyJakrcField(std::string_view key, std::string value, JakrcConfig &config) {
    if (key == "nickname") {
        config.nickname = std::move(value);
        return {};
    }
    if (key == "ident") {
        config.ident = std::move(value);
        return {};
    }
    if (key == "realname") {
        config.realname = std::move(value);
        return {};
    }
    if (key == "server") {
        config.server = std::move(value);
        return {};
    }
    if (key == "port") {
        return applyPortField(value, config);
    }
    if (key == "tls") {
        return applyTlsField(value, config);
    }
    return std::unexpected(invalidValue("Unknown key in jakrc: " + std::string(key)));
}

bool shouldSkipLine(std::string_view trimmed) {
    return trimmed.empty() || trimmed.front() == '#' || trimmed == "---" || trimmed == "...";
}

bool hasYamlKeySeparator(std::string_view trimmed, std::size_t colonPos) {
    return colonPos != std::string_view::npos &&
           (colonPos + 1 == trimmed.size() || isHorizontalSpace(trimmed[colonPos + 1]));
}

ParseStatus parseYamlLine(std::string_view rawLine, JakrcConfig &config) {
    const std::string_view trimmed = trimWhitespace(rawLine);
    if (shouldSkipLine(trimmed)) {
        return {};
    }
    const std::size_t colonPos = trimmed.find(/*ch=*/':');
    if (!hasYamlKeySeparator(trimmed, colonPos)) {
        return std::unexpected(parseError(/*message=*/"Expected 'key: value' line in jakrc"));
    }
    const std::string_view key = trimWhitespace(trimmed.substr(/*pos=*/0, colonPos));
    if (key.empty()) {
        return std::unexpected(parseError(/*message=*/"Empty key in jakrc"));
    }
    auto value = parseYamlScalar(trimmed.substr(/*pos=*/colonPos + 1));
    if (!value.has_value()) {
        return std::unexpected(value.error());
    }
    return applyJakrcField(key, std::move(*value), config);
}

bool isYamlKeyword(std::string_view value) {
    const std::string lower = irc::core::toAsciiLower(value);
    return lower == "true" || lower == "false" || lower == "null" || lower == "~";
}

bool needsYamlQuoting(std::string_view value) {
    if (value.empty()) {
        return true;
    }
    return yamlLeadingChars.find(value.front()) != std::string_view::npos || value.back() == ' ' ||
           isYamlKeyword(value) || value.find_first_of(yamlSpecialChars) != std::string_view::npos;
}

void appendYamlEscapedChar(std::string &out, char chr) {
    constexpr std::array<std::pair<char, std::string_view>, 5> escapes{{
        {'"', "\\\""},
        {'\\', "\\\\"},
        {'\n', "\\n"},
        {'\r', "\\r"},
        {'\t', "\\t"},
    }};
    for (const auto &[raw, encoded] : escapes) {
        if (raw == chr) {
            out += encoded;
            return;
        }
    }
    out.push_back(chr);
}

std::string formatYamlString(std::string_view value) {
    if (!needsYamlQuoting(value)) {
        return std::string(value);
    }
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('"');
    for (const char chr : value) {
        appendYamlEscapedChar(quoted, chr);
    }
    quoted.push_back('"');
    return quoted;
}

bool writeAllFd(int fd, std::string_view data) {
    std::size_t writtenTotal = 0;
    while (writtenTotal < data.size()) {
        const ssize_t written = ::write(fd, data.data() + writtenTotal, data.size() - writtenTotal);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        writtenTotal += static_cast<std::size_t>(written);
    }
    return true;
}

}

std::optional<std::filesystem::path> defaultJakrcPath() {
    const char *home = std::getenv(/*name=*/"HOME");
    if (home == nullptr || home[0] == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path(home) / ".jakrc";
}

std::expected<JakrcConfig, ConfigDiagnostic> parseJakrcYaml(std::string_view yamlText) {
    JakrcConfig config;
    std::size_t start = 0;
    while (start <= yamlText.size()) {
        const std::size_t newlinePos = yamlText.find(/*ch=*/'\n', start);
        const std::string_view line = newlinePos == std::string_view::npos
                                          ? yamlText.substr(start)
                                          : yamlText.substr(start, newlinePos - start);
        if (auto status = parseYamlLine(line, config); !status.has_value()) {
            return std::unexpected(status.error());
        }
        if (newlinePos == std::string_view::npos) {
            break;
        }
        start = newlinePos + 1;
    }
    return config;
}

std::string formatJakrcYaml(const JakrcConfig &config) {
    std::string out;
    out += "nickname: " + formatYamlString(config.nickname) + "\n";
    out += "ident: " + formatYamlString(config.ident) + "\n";
    out += "realname: " + formatYamlString(config.realname) + "\n";
    out += "server: " + formatYamlString(config.server) + "\n";
    if (config.port.has_value()) {
        out += "port: " + std::to_string(*config.port) + "\n";
    }
    if (config.tls.has_value()) {
        out += std::string("tls: ") + (*config.tls ? "true" : "false") + "\n";
    }
    return out;
}

std::expected<JakrcConfig, ConfigDiagnostic> loadJakrcFile(const std::filesystem::path &path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error) || error) {
        return std::unexpected(
            ConfigDiagnostic{ConfigError::FileNotFound, "jakrc file not found: " + path.string()});
    }
    std::ifstream input(path, std::ios::in | std::ios::binary);
    if (!input.is_open()) {
        return std::unexpected(
            ConfigDiagnostic{ConfigError::FileNotFound, "Unable to open jakrc: " + path.string()});
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (input.bad()) {
        return std::unexpected(
            ConfigDiagnostic{ConfigError::FileNotFound, "Failed reading jakrc: " + path.string()});
    }
    return parseJakrcYaml(buffer.str());
}

std::expected<bool, ConfigDiagnostic> saveJakrcIfMissing(const std::filesystem::path &path,
                                                         const JakrcConfig &config) {
    const int flags = O_WRONLY | O_CREAT | O_EXCL;
    FdGuard guard{::open(path.c_str(), flags, jakrcFileMode)};
    if (guard.fd < 0) {
        if (errno == EEXIST) {
            return false;
        }
        return std::unexpected(
            ConfigDiagnostic{ConfigError::InvalidValue, "Unable to write jakrc: " + path.string()});
    }
    const std::string content = formatJakrcYaml(config);
    if (!writeAllFd(guard.fd, content)) {
        guard.closeNow();
        (void)::unlink(path.c_str());
        return std::unexpected(
            ConfigDiagnostic{ConfigError::InvalidValue, "Failed writing jakrc: " + path.string()});
    }
    return true;
}

JakrcConfig jakrcFromConnectConfig(const ConnectConfig &config) {
    return JakrcConfig{
        config.identity.nick, config.identity.user, config.identity.realName,
        config.host,          config.port,          config.tls.enabled,
    };
}

std::expected<void, ConnectError>
connectAndPersistJakrc(IrcClient &client, ConnectConfig config,
                       const std::optional<std::filesystem::path> &jakrcPath) {
    const JakrcConfig snapshot = jakrcFromConnectConfig(config);
    const auto connected = client.connect(std::move(config));
    if (!connected.has_value()) {
        return std::unexpected(connected.error());
    }
    if (jakrcPath.has_value()) {
        (void)saveJakrcIfMissing(*jakrcPath, snapshot);
    }
    return {};
}

}
