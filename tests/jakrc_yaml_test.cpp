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
using irc::app::formatJakrcYaml;
using irc::app::IrcClient;
using irc::app::JakrcConfig;
using irc::app::loadJakrcFile;
using irc::app::parseCliArgs;
using irc::app::parseJakrcYaml;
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

TEST_CASE("YAML parser and serializer round-trip JakrcConfig and reject invalid inputs",
          "[jakrc]") {
    constexpr std::string_view sampleYaml = R"(
# jak default configuration
---
nickname: KojAK_
ident: "kojak"
realname: 'Alice: #1 IRC User'
server: irc.undernet.org # default network
port: 6697
tls: true
...
)";

    const auto parsed = parseJakrcYaml(sampleYaml);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->nickname == "KojAK_");
    REQUIRE(parsed->ident == "kojak");
    REQUIRE(parsed->realname == "Alice: #1 IRC User");
    REQUIRE(parsed->server == "irc.undernet.org");
    REQUIRE(parsed->port == 6697);
    REQUIRE(parsed->tls == true);

    JakrcConfig tricky;
    tricky.nickname = "KojAK_";
    tricky.ident = "kojak";
    tricky.realname = "Alice: #1 \"IRC\" User";
    tricky.server = "irc.undernet.org";
    tricky.port = 6697;
    tricky.tls = true;

    const std::string emitted = formatJakrcYaml(tricky);
    const auto roundTripped = parseJakrcYaml(emitted);
    REQUIRE(roundTripped.has_value());
    REQUIRE(*roundTripped == tricky);

    if (const char *home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
        const auto defaultPath = defaultJakrcPath();
        REQUIRE(defaultPath.has_value());
        REQUIRE(*defaultPath == std::filesystem::path(home) / ".jakrc");
    }

    const auto missingColon = parseJakrcYaml(/*yamlText=*/"not valid yaml");
    REQUIRE_FALSE(missingColon.has_value());
    REQUIRE(missingColon.error().error == ConfigError::ParseError);

    const auto unterminated = parseJakrcYaml(/*yamlText=*/"nickname: \"alice");
    REQUIRE_FALSE(unterminated.has_value());
    REQUIRE(unterminated.error().error == ConfigError::ParseError);

    const auto badPort = parseJakrcYaml(/*yamlText=*/"port: 70000\n");
    REQUIRE_FALSE(badPort.has_value());
    REQUIRE(badPort.error().error == ConfigError::InvalidValue);

    const auto zeroPort = parseJakrcYaml(/*yamlText=*/"port: 0\n");
    REQUIRE_FALSE(zeroPort.has_value());
    REQUIRE(zeroPort.error().error == ConfigError::InvalidValue);

    const auto badTls = parseJakrcYaml(/*yamlText=*/"tls: maybe\n");
    REQUIRE_FALSE(badTls.has_value());
    REQUIRE(badTls.error().error == ConfigError::InvalidValue);

    const auto unknownKey = parseJakrcYaml(/*yamlText=*/"bogus: 123\n");
    REQUIRE_FALSE(unknownKey.has_value());
    REQUIRE(unknownKey.error().error == ConfigError::InvalidValue);
}

TEST_CASE("resolveAppConfig loads jakrc defaults and lets CLI flags override them", "[jakrc]") {
    const TempFileGuard jakrcFile(std::filesystem::temp_directory_path() /
                                  "jak_slice_020_resolve_test.yaml");

    const auto missingResolved = resolveAppConfig(CliOptions{}, jakrcFile.path());
    REQUIRE(missingResolved.has_value());
    REQUIRE(missingResolved->connection.host.empty());

    writeTextFile(jakrcFile.path(), "nickname: KojAK_\n"
                                    "ident: kojak\n"
                                    "realname: Alice Example\n"
                                    "server: irc.undernet.org\n"
                                    "port: 6697\n"
                                    "tls: true\n");

    const auto fromJakrc = resolveAppConfig(CliOptions{}, jakrcFile.path());
    REQUIRE(fromJakrc.has_value());
    REQUIRE(fromJakrc->connection.host == "irc.undernet.org");
    REQUIRE(fromJakrc->connection.port == 6697);
    REQUIRE(fromJakrc->connection.tls.enabled);
    REQUIRE(fromJakrc->connection.identity == Identity{"KojAK_", "kojak", "Alice Example"});

    const std::vector<std::string_view> overrideArgs{
        "--host", "irc.libera.chat", "--nick", "bob", "--port", "6668",
    };
    const auto parsedCli = parseCliArgs(overrideArgs);
    REQUIRE(parsedCli.has_value());
    const auto overridden = resolveAppConfig(*parsedCli, jakrcFile.path());
    REQUIRE(overridden.has_value());
    REQUIRE(overridden->connection.host == "irc.libera.chat");
    REQUIRE(overridden->connection.port == 6668);
    REQUIRE(overridden->connection.identity == Identity{"bob", "kojak", "Alice Example"});

    writeTextFile(jakrcFile.path(), /*content=*/"broken line without colon\n");
    REQUIRE_FALSE(resolveAppConfig(CliOptions{}, jakrcFile.path()).has_value());
}

TEST_CASE("connectAndPersistJakrc auto-creates jakrc on first connect and preserves existing file",
          "[jakrc]") {
    const TempFileGuard jakrcFile(std::filesystem::temp_directory_path() /
                                  "jak_slice_020_persist_test.yaml");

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
        REQUIRE(saved->nickname == "alice");
        REQUIRE(saved->ident == "aliceu");
        REQUIRE(saved->realname == "Alice Example");
        REQUIRE(saved->server == server.host());
        REQUIRE(saved->port == server.port());
        REQUIRE(saved->tls == false);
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
        writeTextFile(jakrcFile.path(), formatJakrcYaml(autoCfg));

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
        REQUIRE(preserved->nickname == "alice");
        REQUIRE(preserved->server == server2.host());
    }
}
