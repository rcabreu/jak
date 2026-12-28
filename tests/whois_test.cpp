#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::IrcClient;
using irc::core::CommandError;
using irc::core::ConnectionState;
using irc::core::Identity;
using irc::core::InputError;
using irc::core::parseUserCommand;
using irc::core::Session;
using irc::core::UserCommand;
using irc::core::WhoisCommand;
using irc::proto::Message;
using irc::proto::Prefix;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

Prefix serverPrefix() { return Prefix{"us.undernet.org", std::nullopt, std::nullopt}; }

Session makeJoinedSession() {
    Session session(defaultIdentity());
    (void)session.onConnected();
    (void)session.onMessage(Message{{}, serverPrefix(), "001", {"alice", "Welcome"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    return session;
}

bool containsLine(const std::vector<std::string> &lines, std::string_view expected) {
    for (const auto &line : lines) {
        if (line == expected) {
            return true;
        }
    }
    return false;
}

}

TEST_CASE("parseUserCommand parses /whois and /wi commands", "[whois][core]") {
    const auto single = parseUserCommand(/*input=*/"/whois bob");
    REQUIRE(single.has_value());
    REQUIRE(*single == UserCommand{WhoisCommand{"bob", std::nullopt}});

    const auto upper = parseUserCommand(/*input=*/"/WHOIS bob");
    REQUIRE(upper.has_value());
    REQUIRE(*upper == UserCommand{WhoisCommand{"bob", std::nullopt}});

    const auto alias = parseUserCommand(/*input=*/"/wi bob");
    REQUIRE(alias.has_value());
    REQUIRE(*alias == UserCommand{WhoisCommand{"bob", std::nullopt}});

    const auto withServer = parseUserCommand(/*input=*/"/whois irc.undernet.org bob");
    REQUIRE(withServer.has_value());
    REQUIRE(*withServer == UserCommand{WhoisCommand{"bob", "irc.undernet.org"}});

    for (const std::string_view bad : {"/whois", "/whois   ", "/wi"}) {
        INFO(bad);
        const auto parsed = parseUserCommand(bad);
        REQUIRE_FALSE(parsed.has_value());
        REQUIRE(parsed.error() == InputError::MissingArgument);
    }
}

TEST_CASE("Session emits WHOIS and formats WHOIS replies into active window", "[whois][core]") {
    Session disconnected(defaultIdentity());
    const auto unreg = disconnected.whois(/*nick=*/"bob");
    REQUIRE_FALSE(unreg.has_value());
    REQUIRE(unreg.error() == CommandError::NotRegistered);

    Session session = makeJoinedSession();
    REQUIRE(session.activeWindow().target == "#jak");

    const auto singleCmd = session.executeInput(/*input=*/"/whois bob");
    REQUIRE(singleCmd.has_value());
    REQUIRE(singleCmd->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "WHOIS", {"bob"}}});

    const auto serverCmd = session.executeInput(/*input=*/"/whois irc.undernet.org bob");
    REQUIRE(serverCmd.has_value());
    REQUIRE(serverCmd->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "WHOIS", {"irc.undernet.org", "bob"}}});

    (void)session.onMessage(
        Message{{}, serverPrefix(), "311", {"alice", "bob", "~b", "host.example", "*", "Bob Ex"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "312", {"alice", "bob", "us.undernet.org", "Undernet US"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "313", {"alice", "bob", "is an IRC operator"}});
    (void)session.onMessage(Message{{}, serverPrefix(), "319", {"alice", "bob", "@#jak +#cpp"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "330", {"alice", "bob", "bob_acct", "is logged in as"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "671", {"alice", "bob", "is using a secure connection"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "317", {"alice", "bob", "45", "1700000000", "seconds idle"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "317", {"alice", "bob", "125", "1700000000", "seconds idle"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "317", {"alice", "bob", "3782", "1700000000", "seconds idle"}});
    (void)session.onMessage(Message{
        {}, serverPrefix(), "317", {"alice", "bob", "90061", "1700000000", "seconds idle"}});
    (void)session.onMessage(
        Message{{}, serverPrefix(), "318", {"alice", "bob", "End of /WHOIS list."}});

    const auto *chanBuf = session.buffer(/*target=*/"#jak");
    REQUIRE(chanBuf != nullptr);
    const auto lines = chanBuf->formattedLines();
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] ~b@host.example (Bob Ex)"));
    REQUIRE(
        containsLine(lines, /*expected=*/"*** [WHOIS bob] server: us.undernet.org (Undernet US)"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] is an IRC operator"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] channels: @#jak +#cpp"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] account: bob_acct"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] is using a secure connection"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] idle: 45s"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] idle: 2m 5s"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] idle: 1h 3m 2s"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] idle: 1d 1h 1m 1s"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] End of WHOIS"));

    const auto *statusBuf = session.buffer(/*target=*/"status");
    REQUIRE(statusBuf != nullptr);
    REQUIRE_FALSE(
        containsLine(statusBuf->formattedLines(), /*expected=*/"*** [WHOIS bob] End of WHOIS"));
}

TEST_CASE("IrcClient runs /whois end to end against FakeIrcServer", "[whois]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":us.undernet.org 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        ExpectCommand{"WHOIS"},
        SendLine{":us.undernet.org 311 alice bob ~b host.example * :Bob Example"},
        SendLine{":us.undernet.org 312 alice bob us.undernet.org :Undernet US"},
        SendLine{":us.undernet.org 319 alice bob :@#jak"},
        SendLine{":us.undernet.org 330 alice bob bob_acct :is logged in as"},
        SendLine{":us.undernet.org 317 alice bob 125 1700000000 :seconds idle"},
        SendLine{":us.undernet.org 318 alice bob :End of /WHOIS list."},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    REQUIRE(
        client.connect(ConnectConfig{server.host(), server.port(), defaultIdentity()}).has_value());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(client.join(/*channel=*/"#jak").has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));

    REQUIRE(client.executeInput(/*input=*/"/whois bob").has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/7, /*timeout=*/2000ms));

    bool sawWhoisWire = false;
    for (const auto &msg : server.receivedMessages()) {
        if (msg.command == "WHOIS" && msg.params == std::vector<std::string>{"bob"}) {
            sawWhoisWire = true;
        }
    }
    REQUIRE(sawWhoisWire);

    const auto lines = client.bufferLines(/*target=*/"#jak");
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] ~b@host.example (Bob Example)"));
    REQUIRE(
        containsLine(lines, /*expected=*/"*** [WHOIS bob] server: us.undernet.org (Undernet US)"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] channels: @#jak"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] account: bob_acct"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] idle: 2m 5s"));
    REQUIRE(containsLine(lines, /*expected=*/"*** [WHOIS bob] End of WHOIS"));
}
