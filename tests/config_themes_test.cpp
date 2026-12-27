#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/app/config.hpp>
#include <irc/core/buffer.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/theme.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::AppConfig;
using irc::app::ConfigError;
using irc::app::IrcClient;
using irc::app::loadConfigFile;
using irc::app::parseConfigToml;
using irc::core::BufferEntry;
using irc::core::ConnectionState;
using irc::core::EntryKind;
using irc::core::Identity;
using irc::core::Session;
using irc::core::TextBuffer;
using irc::proto::Message;
using irc::proto::Prefix;
using irc::tui::defaultBitchxTheme;
using irc::tui::parseThemeColor;
using irc::tui::renderToAnsi;
using irc::tui::renderToString;
using irc::tui::Theme;
using irc::tui::themeByName;
using irc::tui::ThemeColor;
using irc::tui::ViewportSize;
using irc::tui::ViewState;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

std::vector<std::string> splitLines(std::string_view frame) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = frame.find('\n', start);
        if (pos == std::string_view::npos) {
            lines.emplace_back(frame.substr(start));
            break;
        }
        lines.emplace_back(frame.substr(start, pos - start));
        start = pos + 1;
    }
    return lines;
}

class TempFileGuard {
  public:
    explicit TempFileGuard(std::filesystem::path path) : path_(std::move(path)) {}
    ~TempFileGuard() {
        std::error_code ignore;
        std::filesystem::remove(path_, ignore);
    }

    TempFileGuard(const TempFileGuard &) = delete;
    TempFileGuard &operator=(const TempFileGuard &) = delete;

    [[nodiscard]] const std::filesystem::path &path() const { return path_; }

  private:
    std::filesystem::path path_;
};

}

TEST_CASE("TextBuffer and Session enforce scrollback caps and per-window scroll offsets",
          "[config-themes][core]") {
    TextBuffer buffer(/*maxEntries=*/3);
    REQUIRE(buffer.maxEntries() == 3);
    for (int i = 1; i <= 5; ++i) {
        buffer.append(BufferEntry{EntryKind::Message, "bob", "m" + std::to_string(i)});
    }
    REQUIRE(buffer.formattedLines() ==
            std::vector<std::string>{"<bob> m3", "<bob> m4", "<bob> m5"});

    buffer.setMaxEntries(/*maxEntries=*/2);
    REQUIRE(buffer.maxEntries() == 2);
    REQUIRE(buffer.formattedLines() == std::vector<std::string>{"<bob> m4", "<bob> m5"});

    Session session(defaultIdentity(), std::nullopt, /*scrollbackLimit=*/3);
    REQUIRE(session.scrollbackLimit() == 3);
    (void)session.onConnected();
    (void)session.onMessage(
        Message{{}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "001", {"alice", "Welcome"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    for (int i = 1; i <= 5; ++i) {
        (void)session.onMessage(Message{
            {}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"#jak", "line-" + std::to_string(i)}});
    }

    const auto *channelBuf = session.buffer(/*target=*/"#jak");
    REQUIRE(channelBuf != nullptr);
    REQUIRE(channelBuf->formattedLines() ==
            std::vector<std::string>{"<bob> line-3", "<bob> line-4", "<bob> line-5"});

    REQUIRE(session.activeWindow().scrollOffset == 0);
    session.scrollUp(/*lines=*/2);
    REQUIRE(session.activeWindow().scrollOffset == 2);
    session.scrollUp(/*lines=*/50);
    REQUIRE(session.activeWindow().scrollOffset == 3);
    session.scrollDown(/*lines=*/1);
    REQUIRE(session.activeWindow().scrollOffset == 2);

    REQUIRE(session.selectWindow(/*selector=*/"status").has_value());
    REQUIRE(session.activeWindow().scrollOffset == 0);
    REQUIRE(session.selectWindow(/*selector=*/"#jak").has_value());
    REQUIRE(session.activeWindow().scrollOffset == 2);

    session.scrollToBottom();
    REQUIRE(session.activeWindow().scrollOffset == 0);
}

TEST_CASE("TUI supports BitchX themes and clamped scrollback viewport rendering",
          "[config-themes][tui]") {
    const auto bitchx = themeByName(/*name=*/"BitchX");
    const auto matrix = themeByName(/*name=*/"matrix");
    const auto amber = themeByName(/*name=*/"AMBER");
    REQUIRE(bitchx.has_value());
    REQUIRE(*bitchx == defaultBitchxTheme());
    REQUIRE(matrix.has_value());
    REQUIRE(amber.has_value());
    REQUIRE(*matrix != *bitchx);
    REQUIRE(*amber != *bitchx);
    REQUIRE_FALSE(themeByName(/*name=*/"unknown_theme").has_value());

    REQUIRE(parseThemeColor(/*name=*/"blue") == ThemeColor::Blue);
    REQUIRE(parseThemeColor(/*name=*/"CYAN_LIGHT") == ThemeColor::CyanLight);
    REQUIRE(parseThemeColor(/*name=*/"gray_dark") == ThemeColor::GrayDark);
    REQUIRE_FALSE(parseThemeColor(/*name=*/"octarine").has_value());

    ViewState state;
    state.clockText = "12:00";
    state.nick = "alice";
    state.windowNumber = 2;
    state.activeTarget = "#jak";
    state.serverName = "srv";
    state.connectionState = ConnectionState::Registered;
    state.inputText = "hi";
    for (int i = 1; i <= 6; ++i) {
        state.entries.push_back(
            BufferEntry{EntryKind::Message, "u" + std::to_string(i), "msg-" + std::to_string(i)});
    }

    const std::string bitchxPlain = renderToString(state, ViewportSize{40, 5});
    const std::string bitchxAnsi = renderToAnsi(state, ViewportSize{40, 5});
    state.theme = *amber;
    REQUIRE(renderToString(state, ViewportSize{40, 5}) == bitchxPlain);
    REQUIRE(renderToAnsi(state, ViewportSize{40, 5}) != bitchxAnsi);

    state.scrollOffset = 2;
    const auto scrolledLines = splitLines(renderToString(state, ViewportSize{40, 5}));
    REQUIRE(scrolledLines.size() == 5);
    REQUIRE(scrolledLines[0].starts_with("<u2> msg-2"));
    REQUIRE(scrolledLines[1].starts_with("<u3> msg-3"));
    REQUIRE(scrolledLines[2].starts_with("<u4> msg-4"));
    REQUIRE(scrolledLines[3].find("[+2]") != std::string::npos);

    state.scrollOffset = 99;
    const auto clampedLines = splitLines(renderToString(state, ViewportSize{40, 5}));
    REQUIRE(clampedLines[0].starts_with("<u1> msg-1"));
    REQUIRE(clampedLines[1].starts_with("<u2> msg-2"));
    REQUIRE(clampedLines[2].starts_with("<u3> msg-3"));
    REQUIRE(clampedLines[3].find("[+3]") != std::string::npos);
}

TEST_CASE("TOML config parser loads valid configs, defaults, overrides, and rejects bad inputs",
          "[config-themes][config]") {
    constexpr std::string_view fullToml = R"(
[server]
host = "irc.example.net"
port = 6697
auto_join = ["#jak", "#cpp"]

[identity]
nick = "alice"
user = "aliceu"
real_name = "Alice Example"

[tls]
enabled = true
verify_peer = true
ca_cert_file = "/etc/ssl/cert.pem"
server_name = "irc.example.net"

[sasl]
username = "alice"
password = "secret"
authzid = "alice"

[ui]
theme = "matrix"
scrollback = 250

[ui.colors]
bar_background = "red"
accent = "yellow_light"
)";

    const auto parsed = parseConfigToml(fullToml);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->connection.host == "irc.example.net");
    REQUIRE(parsed->connection.port == 6697);
    REQUIRE(parsed->autoJoin == std::vector<std::string>{"#jak", "#cpp"});
    REQUIRE(parsed->connection.identity == Identity{"alice", "aliceu", "Alice Example"});
    REQUIRE(parsed->connection.tls.enabled);
    REQUIRE(parsed->connection.tls.verifyPeer);
    REQUIRE(parsed->connection.tls.caCertFile == "/etc/ssl/cert.pem");
    REQUIRE(parsed->connection.tls.serverName == "irc.example.net");
    REQUIRE(parsed->connection.sasl.has_value());
    REQUIRE(parsed->connection.sasl->username == "alice");
    REQUIRE(parsed->connection.sasl->password == "secret");
    REQUIRE(parsed->connection.sasl->authzid == "alice");
    REQUIRE(parsed->scrollbackLimit == 250);
    REQUIRE(parsed->connection.scrollbackLimit == 250);
    REQUIRE(parsed->theme.name == "matrix");
    REQUIRE(parsed->theme.barBackground == ThemeColor::Red);
    REQUIRE(parsed->theme.accent == ThemeColor::YellowLight);
    REQUIRE(parsed->connection.theme == parsed->theme);

    const auto tlsDefaultPort = parseConfigToml(R"(
[server]
host = "irc.example.net"

[tls]
enabled = true
)");
    REQUIRE(tlsDefaultPort.has_value());
    REQUIRE(tlsDefaultPort->connection.port == 6697);
    REQUIRE(tlsDefaultPort->scrollbackLimit == TextBuffer::defaultMaxEntries);
    REQUIRE(tlsDefaultPort->theme == defaultBitchxTheme());

    const auto syntaxErr = parseConfigToml(/*tomlText=*/"[server\nhost = 123");
    REQUIRE_FALSE(syntaxErr.has_value());
    REQUIRE(syntaxErr.error().error == ConfigError::ParseError);

    const auto badPort = parseConfigToml(/*tomlText=*/"[server]\nport = 70000\n");
    REQUIRE_FALSE(badPort.has_value());
    REQUIRE(badPort.error().error == ConfigError::InvalidValue);

    const auto badScrollback = parseConfigToml(/*tomlText=*/"[ui]\nscrollback = 0\n");
    REQUIRE_FALSE(badScrollback.has_value());
    REQUIRE(badScrollback.error().error == ConfigError::InvalidValue);

    const auto badTheme = parseConfigToml(/*tomlText=*/"[ui]\ntheme = \"nope\"\n");
    REQUIRE_FALSE(badTheme.has_value());
    REQUIRE(badTheme.error().error == ConfigError::InvalidValue);

    const auto badColor = parseConfigToml(/*tomlText=*/"[ui.colors]\naccent = \"octarine\"\n");
    REQUIRE_FALSE(badColor.has_value());
    REQUIRE(badColor.error().error == ConfigError::InvalidValue);

    const TempFileGuard tempFile(std::filesystem::temp_directory_path() /
                                 "jak_slice_009_config_test.toml");
    {
        std::ofstream out(tempFile.path());
        out << fullToml;
    }
    const auto loaded = loadConfigFile(tempFile.path());
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->connection.host == "irc.example.net");
    REQUIRE(loaded->scrollbackLimit == 250);

    const auto missing =
        loadConfigFile(std::filesystem::temp_directory_path() / "jak_does_not_exist_009.toml");
    REQUIRE_FALSE(missing.has_value());
    REQUIRE(missing.error().error == ConfigError::FileNotFound);
}

TEST_CASE("IrcClient applies AppConfig theme and scrollback cap end to end against FakeIrcServer",
          "[config-themes]") {
    const auto parsed = parseConfigToml(R"(
[server]
host = "127.0.0.1"
auto_join = ["#jak"]

[identity]
nick = "alice"
user = "alice"
real_name = "Alice Example"

[ui]
theme = "amber"
scrollback = 4
)");
    REQUIRE(parsed.has_value());
    AppConfig config = *parsed;

    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        SendLine{":bob!~b@h PRIVMSG #jak :m1"},
        SendLine{":bob!~b@h PRIVMSG #jak :m2"},
        SendLine{":bob!~b@h PRIVMSG #jak :m3"},
        SendLine{":bob!~b@h PRIVMSG #jak :m4"},
        SendLine{":bob!~b@h PRIVMSG #jak :m5"},
        SendLine{":alice!~a@h JOIN #done"},
    };
    FakeIrcServer server(std::move(script));
    config.connection.host = server.host();
    config.connection.port = server.port();

    IrcClient client;
    REQUIRE(client.connect(config.connection).has_value());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(client.join(config.autoJoin.front()).has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#done", /*timeout=*/2000ms));
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.executeInput(/*input=*/"/window #jak").has_value());

    REQUIRE(client.bufferLines(/*target=*/"#jak") ==
            std::vector<std::string>{"<bob> m2", "<bob> m3", "<bob> m4", "<bob> m5"});

    const ViewState amberView = client.viewState(/*clockText=*/"19:00");
    REQUIRE(amberView.theme.name == "amber");
    const std::string amberAnsi = renderToAnsi(amberView, ViewportSize{40, 5});

    client.setTheme(defaultBitchxTheme());
    const std::string bitchxAnsi =
        renderToAnsi(client.viewState(/*clockText=*/"19:00"), ViewportSize{40, 5});
    REQUIRE(amberAnsi != bitchxAnsi);

    client.scrollUp(/*lines=*/1);
    const auto scrolled =
        splitLines(renderToString(client.viewState(/*clockText=*/"19:00"), ViewportSize{40, 5}));
    REQUIRE(scrolled[0].starts_with("<bob> m2"));
    REQUIRE(scrolled[1].starts_with("<bob> m3"));
    REQUIRE(scrolled[2].starts_with("<bob> m4"));
    REQUIRE(scrolled[3].find("[+1]") != std::string::npos);

    client.scrollToBottom();
    const auto bottom =
        splitLines(renderToString(client.viewState(/*clockText=*/"19:00"), ViewportSize{40, 5}));
    REQUIRE(bottom[0].starts_with("<bob> m3"));
    REQUIRE(bottom[1].starts_with("<bob> m4"));
    REQUIRE(bottom[2].starts_with("<bob> m5"));
    REQUIRE(bottom[3].find("[+") == std::string::npos);
}
