#include <irc/app/jakrc.hpp>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <fcntl.h>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace irc::app {
namespace {

constexpr mode_t jakrcFileMode = 0600;
constexpr std::string_view hexDigits = "0123456789ABCDEF";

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

bool isTomlControlChar(unsigned char code) { return code < 0x20 || code == 0x7f; }

void appendHexEscape(std::string &out, unsigned char code) {
    out += "\\u00";
    out.push_back(hexDigits[(code >> 4) & 0x0f]);
    out.push_back(hexDigits[code & 0x0f]);
}

void appendTomlEscapedChar(std::string &out, char chr) {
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
    const auto code = static_cast<unsigned char>(chr);
    if (isTomlControlChar(code)) {
        appendHexEscape(out, code);
        return;
    }
    out.push_back(chr);
}

std::string formatTomlString(std::string_view value) {
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('"');
    for (const char chr : value) {
        appendTomlEscapedChar(quoted, chr);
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

std::string formatJakrcToml(const JakrcConfig &config) {
    std::string out;
    out += "[server]\n";
    out += "host = " + formatTomlString(config.server) + "\n";
    if (config.port.has_value()) {
        out += "port = " + std::to_string(*config.port) + "\n";
    }
    out += "\n[identity]\n";
    out += "nick = " + formatTomlString(config.nickname) + "\n";
    out += "user = " + formatTomlString(config.ident) + "\n";
    out += "real_name = " + formatTomlString(config.realname) + "\n";
    if (config.tls.has_value()) {
        out += "\n[tls]\n";
        out += std::string("enabled = ") + (*config.tls ? "true" : "false") + "\n";
    }
    return out;
}

std::expected<AppConfig, ConfigDiagnostic> loadJakrcFile(const std::filesystem::path &path) {
    return loadConfigFile(path);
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
    const std::string content = formatJakrcToml(config);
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
