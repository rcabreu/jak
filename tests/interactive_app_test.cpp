#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/cli.hpp>
#include <irc/app/client.hpp>
#include <irc/core/session.hpp>
#include <irc/tui/controller.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::dispatchUiAction;
using irc::app::IrcClient;
using irc::app::parseCliArgs;
using irc::app::resolveAppConfig;
using irc::core::ConnectionState;
using irc::core::Identity;
using irc::tui::InputController;
using irc::tui::KeyEvent;
using irc::tui::KeyKind;
using irc::tui::UiAction;
using irc::tui::UiActionKind;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

void typeText(InputController &controller, std::string_view text) {
    for (const char chr : text) {
        REQUIRE(controller.handleKey(KeyEvent{KeyKind::Character, chr}).kind == UiActionKind::None);
    }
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

TEST_CASE("InputController handles editing, history, Tab completion, and shortcuts",
          "[interactive][tui]") {
    InputController controller;

    typeText(controller, /*text=*/"helo");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Left}).kind == UiActionKind::None);
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Character, 'l'}).kind == UiActionKind::None);
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::End}).kind == UiActionKind::None);
    typeText(controller, /*text=*/" world!");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Backspace}).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "hello world");
    REQUIRE(controller.cursorPos() == 11);

    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Home}).kind == UiActionKind::None);
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Delete}).kind == UiActionKind::None);
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Character, 'H'}).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "Hello world");

    const UiAction submitted = controller.handleKey(KeyEvent{KeyKind::Enter});
    REQUIRE(submitted == UiAction{UiActionKind::SubmitInput, "Hello world", 0});
    REQUIRE(controller.inputText().empty());
    REQUIRE(controller.cursorPos() == 0);
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Enter}).kind == UiActionKind::None);

    typeText(controller, /*text=*/"second");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Enter}) ==
            UiAction{UiActionKind::SubmitInput, "second", 0});

    typeText(controller, /*text=*/"draft");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Up}).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "second");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Up}).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "Hello world");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Down}).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "second");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Down}).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "draft");

    (void)controller.handleKey(KeyEvent{KeyKind::Enter});
    const std::vector<std::string> nicks{"@alice", "+bob", "carol"};
    typeText(controller, /*text=*/"al");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Tab}, nicks).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "alice: ");

    typeText(controller, /*text=*/"hi bo");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Tab}, nicks).kind == UiActionKind::None);
    REQUIRE(controller.inputText() == "alice: hi bob ");

    REQUIRE(controller.handleKey(KeyEvent{KeyKind::PageUp}) ==
            UiAction{UiActionKind::ScrollUp, "", 10});
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::PageDown}) ==
            UiAction{UiActionKind::ScrollDown, "", 10});
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::CtrlN}) == UiAction{UiActionKind::NextWindow});
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::CtrlP}) == UiAction{UiActionKind::PrevWindow});
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::AltNumber, '\0', 3}) ==
            UiAction{UiActionKind::SelectWindow, "", 3});
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::CtrlC}) == UiAction{UiActionKind::Quit});
}

TEST_CASE("CLI parser resolves flags, merges TOML config, and rejects invalid arguments",
          "[interactive][cli]") {
    const std::vector<std::string_view> versionArgs{"--version"};
    const auto versionOpt = parseCliArgs(versionArgs);
    REQUIRE(versionOpt.has_value());
    REQUIRE(versionOpt->showVersion);

    const std::vector<std::string_view> helpArgs{"-h"};
    const auto helpOpt = parseCliArgs(helpArgs);
    REQUIRE(helpOpt.has_value());
    REQUIRE(helpOpt->showHelp);

    const std::vector<std::string_view> flagArgs{
        "--host", "irc.libera.chat", "--tls",  "--nick",       "alice", "--join", "#jak", "-j",
        "#cpp",   "--theme",         "matrix", "--scrollback", "500",
    };
    const auto parsedFlags = parseCliArgs(flagArgs);
    REQUIRE(parsedFlags.has_value());
    const auto resolvedFlags = resolveAppConfig(*parsedFlags);
    REQUIRE(resolvedFlags.has_value());
    REQUIRE(resolvedFlags->connection.host == "irc.libera.chat");
    REQUIRE(resolvedFlags->connection.port == 6697);
    REQUIRE(resolvedFlags->connection.tls.enabled);
    REQUIRE(resolvedFlags->connection.identity == Identity{"alice", "alice", "alice"});
    REQUIRE(resolvedFlags->autoJoin == std::vector<std::string>{"#jak", "#cpp"});
    REQUIRE(resolvedFlags->connection.autoJoin == std::vector<std::string>{"#jak", "#cpp"});
    REQUIRE(resolvedFlags->theme.name == "matrix");
    REQUIRE(resolvedFlags->scrollbackLimit == 500);

    const TempFileGuard tempFile(std::filesystem::temp_directory_path() /
                                 "jak_slice_011_cli_test.toml");
    {
        std::ofstream out(tempFile.path());
        out << "[server]\nhost = \"a.irc\"\nauto_join = [\"#base\"]\n"
            << "[identity]\nnick = \"bob\"\nuser = \"bob\"\nreal_name = \"Bob\"\n"
            << "[ui]\ntheme = \"bitchx\"\n";
    }
    const std::string configPath = tempFile.path().string();
    const std::vector<std::string_view> overrideArgs{
        "--config", configPath, "--nick", "alice", "--theme", "amber", "--join", "#extra",
    };
    const auto parsedOverride = parseCliArgs(overrideArgs);
    REQUIRE(parsedOverride.has_value());
    const auto merged = resolveAppConfig(*parsedOverride);
    REQUIRE(merged.has_value());
    REQUIRE(merged->connection.host == "a.irc");
    REQUIRE(merged->connection.identity.nick == "alice");
    REQUIRE(merged->theme.name == "amber");
    REQUIRE(merged->autoJoin == std::vector<std::string>{"#base", "#extra"});

    const std::vector<std::string_view> badFlag{"--unknown"};
    REQUIRE_FALSE(parseCliArgs(badFlag).has_value());

    const std::vector<std::string_view> missingVal{"--host"};
    REQUIRE_FALSE(parseCliArgs(missingVal).has_value());

    const std::vector<std::string_view> badPort{"--port", "99999"};
    const auto badPortOpt = parseCliArgs(badPort);
    REQUIRE_FALSE(badPortOpt.has_value());

    const std::vector<std::string_view> badTheme{"--theme", "nope"};
    const auto badThemeOpt = parseCliArgs(badTheme);
    REQUIRE(badThemeOpt.has_value());
    REQUIRE_FALSE(resolveAppConfig(*badThemeOpt).has_value());
}

TEST_CASE("IrcClient auto-joins on 001, triggers update callback, and dispatches UI actions",
          "[interactive]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        SendLine{":alice!~a@h JOIN #dev"},
        SendLine{":bob!~b@h PRIVMSG #dev :ready"},
        ExpectCommand{"PRIVMSG"},
        ExpectCommand{"QUIT"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    std::atomic<int> updateCount{0};
    client.setOnUpdate([&updateCount]() { ++updateCount; });

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.autoJoin = {"#jak", "#dev"};

    REQUIRE(client.connect(config).has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.waitForJoined(/*channel=*/"#dev", /*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#dev", /*count=*/2, /*timeout=*/2000ms));
    REQUIRE(updateCount.load() > 0);
    REQUIRE(client.activeWindow().target == "#dev");

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::PrevWindow}));
    REQUIRE(client.activeWindow().target == "#jak");

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::NextWindow}));
    REQUIRE(client.activeWindow().target == "#dev");

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::ScrollUp, "", 1}));
    REQUIRE(client.activeWindow().scrollOffset == 1);

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::ScrollToBottom}));
    REQUIRE(client.activeWindow().scrollOffset == 0);

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "hello all", 0}));
    REQUIRE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/quit bye", 0}));
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));
}
