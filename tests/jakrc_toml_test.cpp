#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/cli.hpp>
#include <irc/app/client.hpp>
#include <irc/app/config.hpp>
#include <irc/app/jakrc.hpp>
#include <irc/core/session.hpp>

using namespace std::chrono_literals;

using irc::app::CliOptions;
using irc::app::ConfigError;
using irc::app::connectAndPersistJakrc;
using irc::app::ConnectConfig;
using irc::app::defaultJakrcPath;
using irc::app::formatJakrcToml;
using irc::app::IrcClient;
using irc::app::JakrcConfig;
using irc::app::loadJakrcFile;
using irc::app::parseCliArgs;
using irc::app::parseConfigToml;
using irc::app::resolveAppConfig;
using irc::app::saveJakrcIfMissing;
using irc::core::ConnectionState;
using irc::core::Identity;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

class TempFileGuard {
  public:
    explicit TempFileGuard(std::filesystem::path path) : path_(std::move(path)) { removeNow(); }
    ~TempFileGuard() { removeNow(); }

    TempFileGuard(const TempFileGuard &) = delete;
    TempFileGuard &operator=(const TempFileGuard &) = delete;

    [[nodiscard]] const std::filesystem::path &path() const { return path_; }

  private:
    void removeNow() const {
        std::error_code ignore;
        std::filesystem::remove(path_, ignore);
    }

    std::filesystem::path path_;
};

void writeTextFile(const std::filesystem::path &path, std::string_view content) {
    std::ofstream out(path, std::ios::trunc);
    out << content;
}

}

TEST_CASE("formatJakrcToml and loadJakrcFile round-trip TOML and reject invalid inputs",
          "[jakrc]") {
    JakrcConfig tricky;
    tricky.nickname = "KojAK_";
    tricky.ident = "kojak";
    tricky.realname = "Alice \"IRC\" \\User\t#1";
    tricky.server = "irc.undernet.org";
    tricky.port = 6697;
    tricky.tls = true;

    const std::string emitted = formatJakrcToml(tricky);
    const auto parsed = parseConfigToml(emitted);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->connection.identity == Identity{"KojAK_", "kojak", "Alice \"IRC\" \\User\t#1"});
    REQUIRE(parsed->connection.host == "irc.undernet.org");
    REQUIRE(parsed->connection.port == 6697);
    REQUIRE(parsed->connection.tls.enabled);

    if (const char *home = std::getenv(/*name=*/"HOME"); home != nullptr && home[0] != '\0') {
        const auto defaultPath = defaultJakrcPath();
        REQUIRE(defaultPath.has_value());
        REQUIRE(*defaultPath == std::filesystem::path(home) / ".jakrc");
    }

    const TempFileGuard invalidFile(std::filesystem::temp_directory_path() /
                                    "jak_slice_021_invalid_test.toml");
    REQUIRE_FALSE(loadJakrcFile(invalidFile.path()).has_value());

    writeTextFile(invalidFile.path(), /*content=*/"nickname: KojAK_\nserver: irc.undernet.org\n");
    const auto legacyYaml = loadJakrcFile(invalidFile.path());
    REQUIRE_FALSE(legacyYaml.has_value());
    REQUIRE(legacyYaml.error().error == ConfigError::ParseError);

    writeTextFile(invalidFile.path(), /*content=*/"[server]\nport = 70000\n");
    const auto badPort = loadJakrcFile(invalidFile.path());
    REQUIRE_FALSE(badPort.has_value());
    REQUIRE(badPort.error().error == ConfigError::InvalidValue);
}

TEST_CASE("resolveAppConfig layers ~/.jakrc TOML under --config TOML and CLI flags", "[jakrc]") {
    const TempFileGuard jakrcFile(std::filesystem::temp_directory_path() /
                                  "jak_slice_021_resolve_jakrc.toml");
    const TempFileGuard overrideFile(std::filesystem::temp_directory_path() /
                                     "jak_slice_021_resolve_override.toml");

    const auto missingResolved = resolveAppConfig(CliOptions{}, jakrcFile.path());
    REQUIRE(missingResolved.has_value());
    REQUIRE(missingResolved->connection.host.empty());

    writeTextFile(jakrcFile.path(), "[server]\n"
                                    "host = \"irc.undernet.org\"\n"
                                    "port = 6697\n"
                                    "auto_join = [\"#jak\"]\n"
                                    "\n"
                                    "[identity]\n"
                                    "nick = \"KojAK_\"\n"
                                    "user = \"kojak\"\n"
                                    "real_name = \"Alice Example\"\n"
                                    "\n"
                                    "[tls]\n"
                                    "enabled = true\n"
                                    "\n"
                                    "[ui]\n"
                                    "theme = \"matrix\"\n");

    const auto fromJakrc = resolveAppConfig(CliOptions{}, jakrcFile.path());
    REQUIRE(fromJakrc.has_value());
    REQUIRE(fromJakrc->connection.host == "irc.undernet.org");
    REQUIRE(fromJakrc->connection.port == 6697);
    REQUIRE(fromJakrc->connection.tls.enabled);
    REQUIRE(fromJakrc->connection.identity == Identity{"KojAK_", "kojak", "Alice Example"});
    REQUIRE(fromJakrc->autoJoin == std::vector<std::string>{"#jak"});
    REQUIRE(fromJakrc->theme.name == "matrix");

    writeTextFile(overrideFile.path(), "[ui]\n"
                                       "theme = \"amber\"\n");
    const std::vector<std::string_view> layeredArgs{
        "--config", overrideFile.path().c_str(), "--nick", "bob", "--port", "6668",
    };
    const auto parsedLayered = parseCliArgs(layeredArgs);
    REQUIRE(parsedLayered.has_value());
    const auto layered = resolveAppConfig(*parsedLayered, jakrcFile.path());
    REQUIRE(layered.has_value());
    REQUIRE(layered->connection.host == "irc.undernet.org");
    REQUIRE(layered->connection.port == 6668);
    REQUIRE(layered->connection.tls.enabled);
    REQUIRE(layered->connection.identity == Identity{"bob", "kojak", "Alice Example"});
    REQUIRE(layered->theme.name == "amber");

    writeTextFile(jakrcFile.path(), /*content=*/"broken = [\n");
    REQUIRE_FALSE(resolveAppConfig(CliOptions{}, jakrcFile.path()).has_value());
}

TEST_CASE("connectAndPersistJakrc writes TOML ~/.jakrc on first connect and preserves existing",
          "[jakrc]") {
    const TempFileGuard jakrcFile(std::filesystem::temp_directory_path() /
                                  "jak_slice_021_persist_test.toml");

    {
        IrcClient failedClient;
        ConnectConfig badConfig;
        badConfig.host = "127.0.0.1";
        badConfig.port = 1;
        badConfig.identity = Identity{"alice", "aliceu", "Alice Example"};
        REQUIRE_FALSE(
            connectAndPersistJakrc(failedClient, badConfig, jakrcFile.path()).has_value());
        REQUIRE_FALSE(std::filesystem::exists(jakrcFile.path()));
    }

    {
        std::vector<ScriptStep> script = {
            ExpectCommand{"NICK"},
            ExpectCommand{"USER"},
            SendLine{":first.irc 001 alice :Welcome"},
        };
        FakeIrcServer server(std::move(script));
        IrcClient client;

        ConnectConfig config;
        config.host = server.host();
        config.port = server.port();
        config.identity = Identity{"alice", "aliceu", "Alice Example"};

        REQUIRE(connectAndPersistJakrc(client, config, jakrcFile.path()).has_value());
        REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
        REQUIRE(std::filesystem::exists(jakrcFile.path()));

        const auto saved = loadJakrcFile(jakrcFile.path());
        REQUIRE(saved.has_value());
        REQUIRE(saved->connection.identity == Identity{"alice", "aliceu", "Alice Example"});
        REQUIRE(saved->connection.host == server.host());
        REQUIRE(saved->connection.port == server.port());
        REQUIRE_FALSE(saved->connection.tls.enabled);
    }

    {
        std::vector<ScriptStep> script = {
            ExpectCommand{"NICK"},
            ExpectCommand{"USER"},
            SendLine{":second.irc 001 alice :Welcome back"},
        };
        FakeIrcServer server2(std::move(script));

        JakrcConfig autoCfg;
        autoCfg.nickname = "alice";
        autoCfg.ident = "aliceu";
        autoCfg.realname = "Alice Example";
        autoCfg.server = server2.host();
        autoCfg.port = server2.port();
        autoCfg.tls = false;
        writeTextFile(jakrcFile.path(), formatJakrcToml(autoCfg));

        const auto resolved = resolveAppConfig(CliOptions{}, jakrcFile.path());
        REQUIRE(resolved.has_value());

        IrcClient autoClient;
        REQUIRE(
            connectAndPersistJakrc(autoClient, resolved->connection, jakrcFile.path()).has_value());
        REQUIRE(autoClient.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
        REQUIRE(server2.waitForScriptDone(/*timeout=*/2000ms));
        REQUIRE(autoClient.viewState(/*clockText=*/"12:00").serverName == "second.irc");

        JakrcConfig different;
        different.nickname = "other";
        different.server = "irc.other.org";
        const auto secondSave = saveJakrcIfMissing(jakrcFile.path(), different);
        REQUIRE(secondSave.has_value());
        REQUIRE_FALSE(*secondSave);

        const auto preserved = loadJakrcFile(jakrcFile.path());
        REQUIRE(preserved.has_value());
        REQUIRE(preserved->connection.identity.nick == "alice");
        REQUIRE(preserved->connection.host == server2.host());
    }
}
