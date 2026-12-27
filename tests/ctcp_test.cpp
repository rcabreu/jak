#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/buffer.hpp>
#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/ctcp.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::IrcClient;
using irc::core::ActionCommand;
using irc::core::ActionError;
using irc::core::BufferEntry;
using irc::core::ConnectionState;
using irc::core::CtcpCommand;
using irc::core::EntryKind;
using irc::core::formatEntry;
using irc::core::Identity;
using irc::core::InputError;
using irc::core::parseUserCommand;
using irc::core::Session;
using irc::core::UserCommand;
using irc::proto::CtcpMessage;
using irc::proto::formatCtcp;
using irc::proto::Message;
using irc::proto::parseCtcp;
using irc::proto::parseMessage;
using irc::proto::Prefix;
using irc::proto::serializeMessage;
using irc::tui::renderToAnsi;
using irc::tui::renderToString;
using irc::tui::ViewportSize;
using irc::tui::ViewState;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

Session makeJoinedSession() {
    Session session(defaultIdentity());
    (void)session.onConnected();
    (void)session.onMessage(
        Message{{}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "001", {"alice", "Welcome"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    return session;
}

}

TEST_CASE("CTCP codec parses, formats, and round-trips through IRC messages", "[ctcp][proto]") {
    REQUIRE(parseCtcp(/*text=*/"\x01VERSION\x01") == CtcpMessage{"VERSION", ""});
    REQUIRE(parseCtcp(/*text=*/"\x01version\x01") == CtcpMessage{"VERSION", ""});
    REQUIRE(parseCtcp(/*text=*/"\x01"
                               "ACTION waves hello\x01") == CtcpMessage{"ACTION", "waves hello"});
    REQUIRE(parseCtcp(/*text=*/"\x01PING 1700000000") == CtcpMessage{"PING", "1700000000"});

    REQUIRE_FALSE(parseCtcp(/*text=*/"").has_value());
    REQUIRE_FALSE(parseCtcp(/*text=*/"plain text").has_value());
    REQUIRE_FALSE(parseCtcp(/*text=*/"\x01").has_value());
    REQUIRE_FALSE(parseCtcp(/*text=*/"\x01\x01").has_value());
    REQUIRE_FALSE(parseCtcp(/*text=*/"\x01 leading\x01").has_value());
    REQUIRE_FALSE(parseCtcp(/*text=*/"\x01"
                                     "BAD\x01"
                                     "CMD\x01")
                      .has_value());

    REQUIRE(formatCtcp(/*command=*/"version") == "\x01VERSION\x01");
    REQUIRE(formatCtcp(/*command=*/"action", /*params=*/"waves hello") == "\x01"
                                                                          "ACTION waves hello\x01");

    const Message outbound{
        {}, std::nullopt, "PRIVMSG", {"#jak", formatCtcp(/*command=*/"action", /*params=*/"hi")}};
    const auto wire = serializeMessage(outbound);
    REQUIRE(wire.has_value());
    const auto parsedWire = parseMessage(*wire);
    REQUIRE(parsedWire.has_value());
    REQUIRE(parsedWire->params.size() == 2);
    REQUIRE(parseCtcp(parsedWire->params[1]) == CtcpMessage{"ACTION", "hi"});
}

TEST_CASE("parseUserCommand parses /me and /ctcp commands", "[ctcp][core]") {
    const auto me = parseUserCommand(/*input=*/"/me waves hello");
    REQUIRE(me.has_value());
    REQUIRE(*me == UserCommand{ActionCommand{"waves hello"}});

    const auto ctcpVersion = parseUserCommand(/*input=*/"/ctcp bob version");
    REQUIRE(ctcpVersion.has_value());
    REQUIRE(*ctcpVersion == UserCommand{CtcpCommand{"bob", "VERSION", ""}});

    const auto ctcpPing = parseUserCommand(/*input=*/"/CTCP bob ping 123 456");
    REQUIRE(ctcpPing.has_value());
    REQUIRE(*ctcpPing == UserCommand{CtcpCommand{"bob", "PING", "123 456"}});

    for (const std::string_view bad : {"/me", "/me   ", "/ctcp", "/ctcp bob"}) {
        INFO(bad);
        const auto parsed = parseUserCommand(bad);
        REQUIRE_FALSE(parsed.has_value());
        REQUIRE(parsed.error() == InputError::MissingArgument);
    }
}

TEST_CASE("Session handles CTCP VERSION, ACTION, PING, NOTICE replies, and ignores DCC",
          "[ctcp][core]") {
    Session session = makeJoinedSession();
    REQUIRE(session.clientVersion() == Session::defaultClientVersion);

    const auto actionReply = session.onMessage(Message{{},
                                                       Prefix{"bob", "~b", "h"},
                                                       "PRIVMSG",
                                                       {"#jak", "\x01"
                                                                "ACTION waves\x01"}});
    REQUIRE(actionReply.empty());
    const auto *chanBuf = session.buffer(/*target=*/"#jak");
    REQUIRE(chanBuf != nullptr);
    REQUIRE(chanBuf->entries().back() == BufferEntry{EntryKind::Action, "bob", "waves"});
    REQUIRE(formatEntry(chanBuf->entries().back()) == "* bob waves");

    const auto versionReply = session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"alice", "\x01VERSION\x01"}});
    REQUIRE(versionReply == std::vector<Message>{Message{
                                {}, std::nullopt, "NOTICE", {"bob", "\x01VERSION jak 0.1.0\x01"}}});

    session.setClientVersion(/*version=*/"jak 0.2.0-test");
    const auto customVersionReply = session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"alice", "\x01VERSION\x01"}});
    REQUIRE(customVersionReply ==
            std::vector<Message>{
                Message{{}, std::nullopt, "NOTICE", {"bob", "\x01VERSION jak 0.2.0-test\x01"}}});

    const auto pingReply = session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"alice", "\x01PING 98765\x01"}});
    REQUIRE(pingReply == std::vector<Message>{
                             Message{{}, std::nullopt, "NOTICE", {"bob", "\x01PING 98765\x01"}}});

    const auto dccReply =
        session.onMessage(Message{{},
                                  Prefix{"bob", "~b", "h"},
                                  "PRIVMSG",
                                  {"alice", "\x01"
                                            "DCC SEND secret.bin 2130706433 5000 1024\x01"}});
    REQUIRE(dccReply.empty());

    const auto noticeVersionReply = session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "NOTICE", {"alice", "\x01VERSION OtherIRC 1.0\x01"}});
    REQUIRE(noticeVersionReply.empty());

    const auto noticePingReply = session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "NOTICE", {"alice", "\x01PING 123\x01"}});
    REQUIRE(noticePingReply.empty());

    const auto *statusBuf = session.buffer(/*target=*/"status");
    REQUIRE(statusBuf != nullptr);
    bool sawVersionReplyLog = false;
    bool sawDccLog = false;
    for (const auto &line : statusBuf->formattedLines()) {
        if (line == "*** CTCP VERSION reply from bob: OtherIRC 1.0") {
            sawVersionReplyLog = true;
        }
        if (line == "*** CTCP DCC from bob") {
            sawDccLog = true;
        }
    }
    REQUIRE(sawVersionReplyLog);
    REQUIRE(sawDccLog);

    const auto meResult = session.executeInput(/*input=*/"/me celebrates");
    REQUIRE(meResult.has_value());
    REQUIRE(meResult->outbound == std::vector<Message>{Message{{},
                                                               std::nullopt,
                                                               "PRIVMSG",
                                                               {"#jak", "\x01"
                                                                        "ACTION celebrates\x01"}}});
    REQUIRE(session.buffer(/*target=*/"#jak")->formattedLines().back() == "* alice celebrates");

    const auto ctcpResult = session.executeInput(/*input=*/"/ctcp bob version");
    REQUIRE(ctcpResult.has_value());
    REQUIRE(ctcpResult->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "PRIVMSG", {"bob", "\x01VERSION\x01"}}});

    REQUIRE(session.selectWindow(/*selector=*/"status").has_value());
    const auto statusMe = session.executeInput(/*input=*/"/me nope");
    REQUIRE_FALSE(statusMe.has_value());
    REQUIRE(statusMe.error() == ActionError::CannotSendToStatus);
}

TEST_CASE("TUI renders Action entries with classic IRC formatting", "[ctcp][tui]") {
    ViewState state;
    state.clockText = "20:00";
    state.nick = "alice";
    state.windowNumber = 2;
    state.activeTarget = "#jak";
    state.serverName = "fake.irc";
    state.connectionState = ConnectionState::Registered;
    state.entries = {BufferEntry{EntryKind::Action, "alice", "waves hello"}};

    const std::string plain = renderToString(state, ViewportSize{50, 5});
    REQUIRE(plain.find("* alice waves hello") != std::string::npos);

    const std::string ansi = renderToAnsi(state, ViewportSize{50, 5});
    REQUIRE(ansi.find('\x1b') != std::string::npos);
    REQUIRE(ansi.find("waves hello") != std::string::npos);
}

TEST_CASE("IrcClient exchanges CTCP VERSION, PING, and ACTION end to end against FakeIrcServer",
          "[ctcp]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        SendLine{":bob!~b@h PRIVMSG alice :\x01VERSION\x01"},
        ExpectCommand{"NOTICE"},
        SendLine{":bob!~b@h PRIVMSG alice :\x01PING 42\x01"},
        ExpectCommand{"NOTICE"},
        SendLine{":bob!~b@h PRIVMSG #jak :\x01"
                 "ACTION cheers\x01"},
        ExpectCommand{"PRIVMSG"},
        ExpectCommand{"PRIVMSG"},
        SendLine{":bob!~b@h NOTICE alice :\x01VERSION FakeBot 1.0\x01"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    REQUIRE(
        client.connect(ConnectConfig{server.host(), server.port(), defaultIdentity()}).has_value());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(client.join(/*channel=*/"#jak").has_value());
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/2, /*timeout=*/2000ms));

    REQUIRE(client.executeInput(/*input=*/"/me waves back").has_value());
    REQUIRE(client.executeInput(/*input=*/"/ctcp bob version").has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"status", /*count=*/4, /*timeout=*/2000ms));

    const auto received = server.receivedMessages();
    bool sawVersionNotice = false;
    bool sawPingNotice = false;
    bool sawOutboundAction = false;
    bool sawOutboundVersion = false;
    for (const auto &msg : received) {
        if (msg.command == "NOTICE" && msg.params.size() == 2 && msg.params[0] == "bob") {
            if (msg.params[1] == "\x01VERSION jak 0.1.0\x01") {
                sawVersionNotice = true;
            }
            if (msg.params[1] == "\x01PING 42\x01") {
                sawPingNotice = true;
            }
        }
        if (msg.command == "PRIVMSG" && msg.params.size() == 2) {
            if (msg.params[0] == "#jak" && msg.params[1] == "\x01"
                                                            "ACTION waves back\x01") {
                sawOutboundAction = true;
            }
            if (msg.params[0] == "bob" && msg.params[1] == "\x01VERSION\x01") {
                sawOutboundVersion = true;
            }
        }
    }
    REQUIRE(sawVersionNotice);
    REQUIRE(sawPingNotice);
    REQUIRE(sawOutboundAction);
    REQUIRE(sawOutboundVersion);

    const std::string frame =
        renderToString(client.viewState(/*clockText=*/"20:00"), ViewportSize{60, 6});
    REQUIRE(frame.find("* bob cheers") != std::string::npos);
    REQUIRE(frame.find("* alice waves back") != std::string::npos);

    const auto statusLines = client.bufferLines(/*target=*/"status");
    REQUIRE(statusLines.back() == "*** CTCP VERSION reply from bob: FakeBot 1.0");
}
