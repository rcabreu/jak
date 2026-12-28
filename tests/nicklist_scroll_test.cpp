#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/cli.hpp>
#include <irc/app/client.hpp>
#include <irc/core/buffer.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/controller.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::cliUsageText;
using irc::app::ConnectConfig;
using irc::app::dispatchUiAction;
using irc::app::IrcClient;
using irc::core::BufferEntry;
using irc::core::ConnectionState;
using irc::core::EntryKind;
using irc::core::Identity;
using irc::core::Session;
using irc::proto::Message;
using irc::proto::Prefix;
using irc::tui::InputController;
using irc::tui::KeyEvent;
using irc::tui::KeyKind;
using irc::tui::renderToString;
using irc::tui::UiAction;
using irc::tui::UiActionKind;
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

Session makeTwoChannelSession() {
    Session session(defaultIdentity());
    (void)session.onConnected();
    (void)session.onMessage(
        Message{{}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "001", {"alice", "Welcome"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    (void)session.onMessage(
        Message{{},
                Prefix{"fake.irc", std::nullopt, std::nullopt},
                "353",
                {"alice", "=", "#jak", "@alice @bob +carol dave eve frank grace heidi"}});
    (void)session.onMessage(Message{
        {}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "366", {"alice", "#jak", "End"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#dev"}});
    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "353",
                                    {"alice", "=", "#dev", "@alice bob"}});
    (void)session.onMessage(Message{
        {}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "366", {"alice", "#dev", "End"}});
    return session;
}

}

TEST_CASE("Session tracks per-window nicklist offsets and clamps bounds",
          "[nicklist-scroll][core]") {
    Session session = makeTwoChannelSession();

    REQUIRE(session.activeWindow().target == "#dev");
    REQUIRE(session.activeWindow().nicklistOffset == 0);

    REQUIRE(session.selectWindow(/*selector=*/"#jak").has_value());
    REQUIRE(session.activeWindow().nicklistOffset == 0);

    session.scrollNicklistDown(/*lines=*/3);
    REQUIRE(session.activeWindow().nicklistOffset == 3);

    session.scrollNicklistDown(/*lines=*/100);
    REQUIRE(session.activeWindow().nicklistOffset == 7);

    session.scrollNicklistUp(/*lines=*/2);
    REQUIRE(session.activeWindow().nicklistOffset == 5);

    REQUIRE(session.selectWindow(/*selector=*/"#dev").has_value());
    REQUIRE(session.activeWindow().nicklistOffset == 0);

    REQUIRE(session.selectWindow(/*selector=*/"status").has_value());
    session.scrollNicklistDown(/*lines=*/5);
    REQUIRE(session.activeWindow().nicklistOffset == 0);

    REQUIRE(session.selectWindow(/*selector=*/"#jak").has_value());
    REQUIRE(session.activeWindow().nicklistOffset == 5);

    for (const std::string_view nick : {"dave", "eve", "frank", "grace", "heidi"}) {
        (void)session.onMessage(Message{{}, Prefix{std::string(nick), "~u", "h"}, "QUIT", {"bye"}});
    }
    session.scrollNicklistUp(/*lines=*/1);
    REQUIRE(session.activeWindow().nicklistOffset == 1);

    session.resetNicklistScroll();
    REQUIRE(session.activeWindow().nicklistOffset == 0);
}

TEST_CASE("TUI renders nicklist slice with clamped offset and scroll indicators",
          "[nicklist-scroll][tui]") {
    ViewState state;
    state.clockText = "12:00";
    state.nick = "alice";
    state.windowNumber = 2;
    state.activeTarget = "#jak";
    state.serverName = "fake.irc";
    state.connectionState = ConnectionState::Registered;
    state.nicks = {"@alice", "@bob", "+carol", "dave", "eve", "frank", "grace", "heidi"};
    state.entries = {BufferEntry{EntryKind::Message, "bob", "hello"}};

    state.nicklistOffset = 0;
    const auto topLines = splitLines(renderToString(state, ViewportSize{80, 7}));
    REQUIRE(topLines.size() == 7);
    REQUIRE(topLines[0].find("| @alice") != std::string::npos);
    REQUIRE(topLines[0].back() != '^');
    REQUIRE(topLines[4].find("| eve") != std::string::npos);
    REQUIRE(topLines[4].back() == 'v');
    REQUIRE(topLines[4].find("frank") == std::string::npos);

    state.nicklistOffset = 2;
    const auto midLines = splitLines(renderToString(state, ViewportSize{80, 7}));
    REQUIRE(midLines[0].find("| +carol") != std::string::npos);
    REQUIRE(midLines[0].back() == '^');
    REQUIRE(midLines[4].find("| grace") != std::string::npos);
    REQUIRE(midLines[4].back() == 'v');
    REQUIRE(midLines[0].find("@alice") == std::string::npos);
    REQUIRE(midLines[4].find("heidi") == std::string::npos);

    state.nicklistOffset = 99;
    const auto bottomLines = splitLines(renderToString(state, ViewportSize{80, 7}));
    REQUIRE(bottomLines[0].find("| dave") != std::string::npos);
    REQUIRE(bottomLines[0].back() == '^');
    REQUIRE(bottomLines[4].find("| heidi") != std::string::npos);
    REQUIRE(bottomLines[4].back() != 'v');

    state.nicks = {"@alice", "@bob", "+carol"};
    state.nicklistOffset = 10;
    const auto shortLines = splitLines(renderToString(state, ViewportSize{80, 7}));
    REQUIRE(shortLines[0].find("| @alice") != std::string::npos);
    REQUIRE(shortLines[0].back() != '^');
    REQUIRE(shortLines[2].find("| +carol") != std::string::npos);
    REQUIRE(shortLines[4].back() != 'v');
}

TEST_CASE("InputController maps Ctrl+U and Ctrl+D to nicklist scroll actions",
          "[nicklist-scroll][tui]") {
    InputController controller;
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::Character, 'x'}).kind == UiActionKind::None);
    REQUIRE(
        controller.handleKey(KeyEvent{KeyKind::CtrlU}) ==
        UiAction{UiActionKind::ScrollNicklistUp, "", InputController::defaultNicklistScrollStep});
    REQUIRE(
        controller.handleKey(KeyEvent{KeyKind::CtrlD}) ==
        UiAction{UiActionKind::ScrollNicklistDown, "", InputController::defaultNicklistScrollStep});
    REQUIRE(controller.inputText() == "x");
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::PageUp}) ==
            UiAction{UiActionKind::ScrollUp, "", InputController::defaultScrollStep});
    REQUIRE(controller.handleKey(KeyEvent{KeyKind::PageDown}) ==
            UiAction{UiActionKind::ScrollDown, "", InputController::defaultScrollStep});
}

TEST_CASE("IrcClient and dispatchUiAction scroll nicklist end to end against FakeIrcServer",
          "[nicklist-scroll]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        SendLine{":fake.irc 353 alice = #jak :@alice @bob +carol dave eve frank grace heidi"},
        SendLine{":fake.irc 366 alice #jak :End of /NAMES list"},
        SendLine{":bob!~b@h PRIVMSG #jak :ready"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.autoJoin = {"#jak"};

    REQUIRE(client.connect(config).has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/2, /*timeout=*/2000ms));
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));

    REQUIRE(client.activeWindow().nicklistOffset == 0);
    const auto initialFrame =
        renderToString(client.viewState(/*clockText=*/"12:00"), ViewportSize{80, 7});
    REQUIRE(initialFrame.find("| @alice") != std::string::npos);
    REQUIRE(initialFrame.find("| heidi") == std::string::npos);

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::ScrollNicklistDown, "", 3}));
    REQUIRE(client.activeWindow().nicklistOffset == 3);
    REQUIRE(client.viewState(/*clockText=*/"12:00").nicklistOffset == 3);
    const auto downLines =
        splitLines(renderToString(client.viewState(/*clockText=*/"12:00"), ViewportSize{80, 7}));
    REQUIRE(downLines[0].find("| dave") != std::string::npos);
    REQUIRE(downLines[0].back() == '^');
    REQUIRE(downLines[4].find("| heidi") != std::string::npos);
    REQUIRE(downLines[0].find("@alice") == std::string::npos);

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::ScrollNicklistUp, "", 2}));
    REQUIRE(client.activeWindow().nicklistOffset == 1);
    const auto upLines =
        splitLines(renderToString(client.viewState(/*clockText=*/"12:00"), ViewportSize{80, 7}));
    REQUIRE(upLines[0].find("| @bob") != std::string::npos);
    REQUIRE(upLines[0].back() == '^');
    REQUIRE(upLines[4].find("| frank") != std::string::npos);
    REQUIRE(upLines[4].back() == 'v');

    client.resetNicklistScroll();
    REQUIRE(client.activeWindow().nicklistOffset == 0);
    const auto resetFrame =
        renderToString(client.viewState(/*clockText=*/"12:00"), ViewportSize{80, 7});
    REQUIRE(resetFrame.find("| @alice") != std::string::npos);

    const std::string usage = cliUsageText();
    REQUIRE(usage.find("Ctrl+U") != std::string::npos);
    REQUIRE(usage.find("Ctrl+D") != std::string::npos);
}
