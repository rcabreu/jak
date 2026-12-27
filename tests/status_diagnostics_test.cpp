#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/cli.hpp>
#include <irc/app/client.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/controller.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::dispatchUiAction;
using irc::app::IrcClient;
using irc::core::ConnectionState;
using irc::core::Identity;
using irc::core::Session;
using irc::proto::Message;
using irc::proto::Prefix;
using irc::tui::UiAction;
using irc::tui::UiActionKind;
using jak::test::CloseConnection;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

bool containsLine(const std::vector<std::string> &lines, std::string_view expected) {
    for (const auto &line : lines) {
        if (line == expected) {
            return true;
        }
    }
    return false;
}

bool containsSubstring(const std::vector<std::string> &lines, std::string_view needle) {
    for (const auto &line : lines) {
        if (line.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}

TEST_CASE("Session routes server/AUTH notices, ERROR, numerics, and disconnect reason to status",
          "[diagnostics][core]") {
    Session session(defaultIdentity());
    (void)session.onConnected();

    (void)session.onMessage(
        Message{{}, std::nullopt, "NOTICE", {"AUTH", "*** Looking up your hostname..."}});
    (void)session.onMessage(Message{{},
                                    Prefix{"us.undernet.org", std::nullopt, std::nullopt},
                                    "NOTICE",
                                    {"*", "*** Checking Ident"}});
    (void)session.onMessage(Message{{},
                                    Prefix{"us.undernet.org", std::nullopt, std::nullopt},
                                    "433",
                                    {"*", "alice", "Nickname is already in use"}});
    (void)session.onMessage(Message{{},
                                    Prefix{"us.undernet.org", std::nullopt, std::nullopt},
                                    "372",
                                    {"alice", "- Welcome to Undernet"}});
    (void)session.onMessage(Message{
        {}, Prefix{"NickServ", "services", "irc.net"}, "NOTICE", {"alice", "Please identify"}});
    (void)session.onMessage(Message{{}, std::nullopt, "ERROR", {"Closing Link: alice (G-lined)"}});
    session.onDisconnected(/*reason=*/"End of file");
    session.onDisconnected(/*reason=*/"Duplicate call ignored");

    REQUIRE(session.buffer(/*target=*/"auth") == nullptr);
    const auto *statusBuf = session.buffer(/*target=*/"status");
    REQUIRE(statusBuf != nullptr);
    const auto lines = statusBuf->formattedLines();
    REQUIRE(containsLine(lines, /*expected=*/"*** *** Looking up your hostname..."));
    REQUIRE(containsLine(lines, /*expected=*/"*** *** Checking Ident"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [433] alice Nickname is already in use"));
    REQUIRE(containsLine(lines, /*expected=*/"*** - Welcome to Undernet"));
    REQUIRE(containsLine(lines, /*expected=*/"*** -NickServ- Please identify"));
    REQUIRE(containsLine(lines, /*expected=*/"*** ERROR: Closing Link: alice (G-lined)"));
    REQUIRE(containsLine(lines, /*expected=*/"*** Disconnected from server (End of file)"));
    REQUIRE_FALSE(containsSubstring(lines, /*needle=*/"Duplicate call ignored"));

    session.appendLocalNotice(/*text=*/"Local diagnostic");
    REQUIRE(session.buffer(/*target=*/"status")->formattedLines().back() == "*** Local diagnostic");
}

TEST_CASE("IrcClient surfaces rejected registration diagnostics and local command errors",
          "[diagnostics]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{"NOTICE AUTH :*** Looking up your hostname..."},
        SendLine{":us.undernet.org 465 alice :You are banned from this server"},
        SendLine{"ERROR :Closing Link: alice (G-lined)"},
        CloseConnection{},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    REQUIRE(
        client.connect(ConnectConfig{server.host(), server.port(), defaultIdentity()}).has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));

    const auto statusLines = client.bufferLines(/*target=*/"status");
    REQUIRE(containsSubstring(statusLines, /*needle=*/"Looking up your hostname"));
    REQUIRE(containsSubstring(statusLines, /*needle=*/"[465] You are banned from this server"));
    REQUIRE(containsSubstring(statusLines, /*needle=*/"ERROR: Closing Link: alice (G-lined)"));
    REQUIRE(containsSubstring(statusLines, /*needle=*/"Disconnected from server"));

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/bogus", 0}));
    const auto afterError = client.bufferLines(/*target=*/"status");
    REQUIRE(afterError.size() > statusLines.size());
    REQUIRE(containsSubstring(afterError, /*needle=*/"Unknown command"));
}
