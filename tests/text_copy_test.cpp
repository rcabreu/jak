#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/cli.hpp>
#include <irc/app/client.hpp>
#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/tui/clipboard.hpp>
#include <irc/tui/controller.hpp>
#include <irc/tui/terminal.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::dispatchUiAction;
using irc::app::IrcClient;
using irc::app::joinRecentLines;
using irc::core::ConnectionState;
using irc::core::CopyCommand;
using irc::core::Identity;
using irc::core::InputError;
using irc::core::parseUserCommand;
using irc::core::UserCommand;
using irc::tui::formatOsc52Copy;
using irc::tui::TerminalApp;
using irc::tui::TerminalHooks;
using irc::tui::TerminalOptions;
using irc::tui::UiAction;
using irc::tui::UiActionKind;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

}

TEST_CASE("parseUserCommand parses /copy and rejects invalid counts", "[copy][core]") {
    const auto single = parseUserCommand(/*input=*/"/copy");
    REQUIRE(single.has_value());
    REQUIRE(*single == UserCommand{CopyCommand{1}});

    const auto upper = parseUserCommand(/*input=*/"/COPY 5");
    REQUIRE(upper.has_value());
    REQUIRE(*upper == UserCommand{CopyCommand{5}});

    for (const std::string_view bad : {"/copy 0", "/copy -1", "/copy abc", "/copy 1001"}) {
        INFO(bad);
        const auto parsed = parseUserCommand(bad);
        REQUIRE_FALSE(parsed.has_value());
        REQUIRE(parsed.error() == InputError::MissingArgument);
    }
}

TEST_CASE("OSC 52 encoder, TerminalApp mouse default, and recent line joiner work cleanly",
          "[copy][tui]") {
    REQUIRE(formatOsc52Copy(/*text=*/"").empty());
    REQUIRE(formatOsc52Copy(/*text=*/"hello") == "\x1b]52;c;aGVsbG8=\x07");

    TerminalApp defaultApp(TerminalHooks{});
    REQUIRE_FALSE(defaultApp.tracksMouse());

    TerminalApp trackingApp(TerminalHooks{}, TerminalOptions{true});
    REQUIRE(trackingApp.tracksMouse());

    const std::vector<std::string> lines{"one", "two", "three"};
    REQUIRE(joinRecentLines(lines, /*count=*/1) == "three");
    REQUIRE(joinRecentLines(lines, /*count=*/2) == "two\nthree");
    REQUIRE(joinRecentLines(lines, /*count=*/10) == "one\ntwo\nthree");
    REQUIRE(joinRecentLines({}, /*count=*/3).empty());
}

TEST_CASE("dispatchUiAction executes /copy against FakeIrcServer without touching host clipboard",
          "[copy]") {
    IrcClient offlineClient;
    std::vector<std::string> copied;
    const auto capture = [&copied](std::string_view text) {
        copied.emplace_back(text);
        return true;
    };

    REQUIRE_FALSE(
        dispatchUiAction(offlineClient, UiAction{UiActionKind::SubmitInput, "/copy", 0}, capture));
    REQUIRE(copied.empty());
    REQUIRE(offlineClient.bufferLines(/*target=*/"status").back() ==
            "*** Nothing to copy in active window");

    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        SendLine{":bob!~b@h PRIVMSG #jak :first line"},
        SendLine{":carol!~c@h PRIVMSG #jak :second line"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    REQUIRE(
        client.connect(ConnectConfig{server.host(), server.port(), defaultIdentity()}).has_value());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(client.join(/*channel=*/"#jak").has_value());
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/3, /*timeout=*/2000ms));
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));

    REQUIRE_FALSE(
        dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/copy", 0}, capture));
    REQUIRE(copied.size() == 1);
    REQUIRE(copied.back() == "<carol> second line");
    REQUIRE(client.bufferLines(/*target=*/"#jak").back() == "*** Copied 1 line to clipboard");

    REQUIRE_FALSE(
        dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/copy 2", 0}, capture));
    REQUIRE(copied.size() == 2);
    REQUIRE(copied.back() == "<carol> second line\n*** Copied 1 line to clipboard");
    REQUIRE(client.bufferLines(/*target=*/"#jak").back() == "*** Copied 2 lines to clipboard");

    const auto failingWriter = [](std::string_view) { return false; };
    REQUIRE_FALSE(
        dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/copy", 0}, failingWriter));
    REQUIRE(client.bufferLines(/*target=*/"#jak").back() == "*** Failed to copy to clipboard");
}
