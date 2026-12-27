#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::IrcClient;
using irc::core::ActionError;
using irc::core::ConnectionState;
using irc::core::Identity;
using irc::core::InputError;
using irc::core::JoinCommand;
using irc::core::MsgCommand;
using irc::core::parseUserCommand;
using irc::core::PartCommand;
using irc::core::QuitCommand;
using irc::core::SayCommand;
using irc::core::Session;
using irc::core::UserCommand;
using irc::core::WindowCommand;
using irc::core::WindowInfo;
using irc::proto::Message;
using irc::proto::Prefix;
using irc::tui::renderToString;
using irc::tui::ViewportSize;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

Session makeRegisteredSession() {
    Session session(defaultIdentity());
    (void)session.onConnected();
    (void)session.onMessage(Message{
        {},
        Prefix{"fake.irc", std::nullopt, std::nullopt},
        "001",
        {"alice", "Welcome to FakeIRC"},
    });
    return session;
}

}

TEST_CASE("parseUserCommand parses slash commands, plain text, and errors", "[windows][core]") {
    struct SuccessCase {
        std::string input;
        UserCommand expected;
    };

    const std::vector<SuccessCase> validCases = {
        {"hello world", SayCommand{"hello world"}},
        {"/join #jak", JoinCommand{"#jak"}},
        {"/JOIN #dev", JoinCommand{"#dev"}},
        {"/part", PartCommand{std::nullopt, std::nullopt}},
        {"/part #jak", PartCommand{"#jak", std::nullopt}},
        {"/part #jak leaving now", PartCommand{"#jak", "leaving now"}},
        {"/part brb soon", PartCommand{std::nullopt, "brb soon"}},
        {"/msg carol hey there friend", MsgCommand{"carol", "hey there friend"}},
        {"/window 2", WindowCommand{"2"}},
        {"/win next", WindowCommand{"next"}},
        {"/WINDOW prev", WindowCommand{"prev"}},
        {"/window #jak", WindowCommand{"#jak"}},
        {"/quit", QuitCommand{std::nullopt}},
        {"/quit cya later", QuitCommand{"cya later"}},
    };

    for (const auto &testCase : validCases) {
        INFO(testCase.input);
        const auto parsed = parseUserCommand(testCase.input);
        REQUIRE(parsed.has_value());
        REQUIRE(*parsed == testCase.expected);
    }

    struct ErrorCase {
        std::string input;
        InputError expected;
    };

    const std::vector<ErrorCase> errorCases = {
        {"", InputError::EmptyInput},
        {"    ", InputError::EmptyInput},
        {"/", InputError::UnknownCommand},
        {"/unknown foo", InputError::UnknownCommand},
        {"/join", InputError::MissingArgument},
        {"/join   ", InputError::MissingArgument},
        {"/msg", InputError::MissingArgument},
        {"/msg carol", InputError::MissingArgument},
        {"/msg carol   ", InputError::MissingArgument},
        {"/window", InputError::MissingArgument},
        {"/win   ", InputError::MissingArgument},
    };

    for (const auto &testCase : errorCases) {
        INFO(testCase.input);
        const auto parsed = parseUserCommand(testCase.input);
        REQUIRE_FALSE(parsed.has_value());
        REQUIRE(parsed.error() == testCase.expected);
    }
}

TEST_CASE("Session manages multiple windows, activity flags, switching, and PART",
          "[windows][core]") {
    Session session = makeRegisteredSession();

    REQUIRE(session.windows() == std::vector<WindowInfo>{WindowInfo{1, "status", false}});
    REQUIRE(session.activeWindow() == WindowInfo{1, "status", false});

    const auto statusSay = session.executeInput(/*input=*/"hello");
    REQUIRE_FALSE(statusSay.has_value());
    REQUIRE(statusSay.error() == ActionError::CannotSendToStatus);

    const auto statusPart = session.executeInput(/*input=*/"/part");
    REQUIRE_FALSE(statusPart.has_value());
    REQUIRE(statusPart.error() == ActionError::InvalidChannel);

    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    REQUIRE(session.activeWindow() == WindowInfo{2, "#jak", false});

    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#dev"}});
    REQUIRE(session.activeWindow() == WindowInfo{3, "#dev", false});
    REQUIRE(session.windows() == std::vector<WindowInfo>{
                                     WindowInfo{1, "status", false},
                                     WindowInfo{2, "#jak", false},
                                     WindowInfo{3, "#dev", false},
                                 });

    (void)session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"#jak", "ping in jak"}});
    (void)session.onMessage(Message{{}, Prefix{"carol", "~c", "h"}, "PRIVMSG", {"alice", "psst"}});

    REQUIRE(session.activeWindow() == WindowInfo{3, "#dev", false});
    REQUIRE(session.windows() == std::vector<WindowInfo>{
                                     WindowInfo{1, "status", false},
                                     WindowInfo{2, "#jak", true},
                                     WindowInfo{3, "#dev", false},
                                     WindowInfo{4, "carol", true},
                                 });

    REQUIRE(session.executeInput(/*input=*/"/window 2").has_value());
    REQUIRE(session.activeWindow() == WindowInfo{2, "#jak", false});

    const auto sayJak = session.executeInput(/*input=*/"hi team");
    REQUIRE(sayJak.has_value());
    REQUIRE_FALSE(sayJak->quitRequested);
    REQUIRE(sayJak->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "PRIVMSG", {"#jak", "hi team"}}});

    REQUIRE(session.executeInput(/*input=*/"/window next").has_value());
    REQUIRE(session.activeWindow().target == "#dev");
    REQUIRE(session.executeInput(/*input=*/"/window prev").has_value());
    REQUIRE(session.activeWindow().target == "#jak");
    REQUIRE(session.executeInput(/*input=*/"/win carol").has_value());
    REQUIRE(session.activeWindow() == WindowInfo{4, "carol", false});

    const auto badWinNum = session.executeInput(/*input=*/"/window 99");
    REQUIRE_FALSE(badWinNum.has_value());
    REQUIRE(badWinNum.error() == ActionError::WindowNotFound);

    const auto badWinName = session.executeInput(/*input=*/"/window #missing");
    REQUIRE_FALSE(badWinName.has_value());
    REQUIRE(badWinName.error() == ActionError::WindowNotFound);

    const auto notJoinedPart = session.executeInput(/*input=*/"/part #other");
    REQUIRE_FALSE(notJoinedPart.has_value());
    REQUIRE(notJoinedPart.error() == ActionError::NotInChannel);

    const auto partDev = session.executeInput(/*input=*/"/part #dev going away");
    REQUIRE(partDev.has_value());
    REQUIRE(partDev->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "PART", {"#dev", "going away"}}});

    (void)session.onMessage(
        Message{{}, Prefix{"alice", "~a", "h"}, "PART", {"#dev", "going away"}});
    REQUIRE_FALSE(session.isJoined(/*channel=*/"#dev"));
    REQUIRE(session.windows() == std::vector<WindowInfo>{
                                     WindowInfo{1, "status", false},
                                     WindowInfo{2, "#jak", false},
                                     WindowInfo{3, "carol", false},
                                 });
    REQUIRE(session.activeWindow() == WindowInfo{3, "carol", false});
    const auto *devBuf = session.buffer(/*target=*/"#dev");
    REQUIRE(devBuf != nullptr);
    REQUIRE(devBuf->formattedLines().back() == "*** alice has left #dev (going away)");

    REQUIRE(session.executeInput(/*input=*/"/window #jak").has_value());
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "PART", {"#jak"}});
    REQUIRE(session.activeWindow() == WindowInfo{1, "status", false});

    const auto quitResult = session.executeInput(/*input=*/"/quit goodbye");
    REQUIRE(quitResult.has_value());
    REQUIRE(quitResult->quitRequested);
    REQUIRE(quitResult->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "QUIT", {"goodbye"}}});
}

TEST_CASE("IrcClient runs multi-window slash commands end to end and renders TUI state",
          "[windows]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@host JOIN #jak"},
        SendLine{":bob!~b@host PRIVMSG #jak :welcome to jak"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@host JOIN #dev"},
        ExpectCommand{"PRIVMSG"},
        ExpectCommand{"PRIVMSG"},
        ExpectCommand{"PART"},
        SendLine{":alice!~a@host PART #dev :bye"},
        ExpectCommand{"QUIT"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    const auto connected = client.connect(ConnectConfig{
        server.host(),
        server.port(),
        defaultIdentity(),
    });
    REQUIRE(connected.has_value());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));

    REQUIRE(client.executeInput(/*input=*/"/join #jak").has_value());
    REQUIRE(client.waitForActiveTarget(/*target=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/2, /*timeout=*/2000ms));

    REQUIRE(client.executeInput(/*input=*/"/join #dev").has_value());
    REQUIRE(client.waitForActiveTarget(/*target=*/"#dev", /*timeout=*/2000ms));
    REQUIRE(client.executeInput(/*input=*/"hello dev").has_value());

    REQUIRE(client.executeInput(/*input=*/"/window 2").has_value());
    REQUIRE(client.activeWindow().number == 2);
    REQUIRE(client.activeWindow().target == "#jak");

    const auto frame = renderToString(
        client.viewState(/*clockText=*/"17:20", /*inputText=*/"/window 2"), ViewportSize{80, 8});
    REQUIRE(frame.find("<bob> welcome to jak") != std::string::npos);
    REQUIRE(frame.find("[17:20] [alice] [2:#jak] [fake.irc] [registered]") != std::string::npos);
    REQUIRE(frame.find("[#jak] /window 2") != std::string::npos);

    REQUIRE(client.executeInput(/*input=*/"/msg carol hi carol").has_value());
    REQUIRE(client.bufferLines(/*target=*/"carol") == std::vector<std::string>{"<alice> hi carol"});

    REQUIRE(client.executeInput(/*input=*/"/part #dev bye").has_value());
    REQUIRE(client.waitForBufferCount(/*target=*/"#dev", /*count=*/3, /*timeout=*/2000ms));

    REQUIRE(client.executeInput(/*input=*/"/quit cya").has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));

    const auto messages = server.receivedMessages();
    REQUIRE(messages.size() == 8);
    REQUIRE(messages[2].command == "JOIN");
    REQUIRE(messages[2].params == std::vector<std::string>{"#jak"});
    REQUIRE(messages[3].command == "JOIN");
    REQUIRE(messages[3].params == std::vector<std::string>{"#dev"});
    REQUIRE(messages[4].command == "PRIVMSG");
    REQUIRE(messages[4].params == std::vector<std::string>{"#dev", "hello dev"});
    REQUIRE(messages[5].command == "PRIVMSG");
    REQUIRE(messages[5].params == std::vector<std::string>{"carol", "hi carol"});
    REQUIRE(messages[6].command == "PART");
    REQUIRE(messages[6].params == std::vector<std::string>{"#dev", "bye"});
    REQUIRE(messages[7].command == "QUIT");
    REQUIRE(messages[7].params == std::vector<std::string>{"cya"});
}

TEST_CASE("IrcClient rejects executeInput while disconnected", "[windows]") {
    IrcClient client;

    const auto joinResult = client.executeInput(/*input=*/"/join #jak");
    REQUIRE_FALSE(joinResult.has_value());
    REQUIRE(joinResult.error() == ActionError::NotRegistered);

    const auto sayResult = client.executeInput(/*input=*/"hello");
    REQUIRE_FALSE(sayResult.has_value());
    REQUIRE(sayResult.error() == ActionError::NotRegistered);

    REQUIRE(client.activeWindow() == WindowInfo{1, "status", false});
    REQUIRE(client.windows() == std::vector<WindowInfo>{WindowInfo{1, "status", false}});
}
