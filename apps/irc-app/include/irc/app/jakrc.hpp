#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <irc/app/client.hpp>
#include <irc/app/config.hpp>
#include <optional>
#include <string>

namespace irc::app {

struct JakrcConfig {
    std::string nickname;
    std::string ident;
    std::string realname;
    std::string server;
    std::optional<std::uint16_t> port;
    std::optional<bool> tls;
    bool operator==(const JakrcConfig &) const = default;
};

[[nodiscard]] std::optional<std::filesystem::path> defaultJakrcPath();

[[nodiscard]] std::string formatJakrcToml(const JakrcConfig &config);

[[nodiscard]] std::expected<AppConfig, ConfigDiagnostic>
loadJakrcFile(const std::filesystem::path &path);

[[nodiscard]] std::expected<bool, ConfigDiagnostic>
saveJakrcIfMissing(const std::filesystem::path &path, const JakrcConfig &config);

[[nodiscard]] JakrcConfig jakrcFromConnectConfig(const ConnectConfig &config);

[[nodiscard]] std::expected<void, ConnectError>
connectAndPersistJakrc(IrcClient &client, ConnectConfig config,
                       const std::optional<std::filesystem::path> &jakrcPath);

}
