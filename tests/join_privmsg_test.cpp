#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/buffer.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::IrcClient;
using irc::core::BufferEntry;
using irc::core::CommandError;
using irc::core::ConnectionState;
using irc::core::EntryKind;
using irc::core::formatEntry;
using irc::core::Identity;
using irc::core::Session;
using irc::core::TextBuffer;
using irc::proto::Message;
using irc::proto::Prefix;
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

TEST_CASE("TextBuffer stores entries in order and formats display lines", "[join-privmsg][core]") {
    TextBuffer buffer;
    REQUIRE(buffer.entries().empty());
    REQUIRE(buffer.formattedLines().empty());

    const BufferEntry systemEntry{EntryKind::System, "fake.irc", "Welcome to FakeIRC"};
    const BufferEntry joinEntry{EntryKind::Join, "alice", "#jak"};
    const BufferEntry msgEntry{EntryKind::Message, "bob", "hello world"};

    REQUIRE(formatEntry(systemEntry) == "*** Welcome to FakeIRC");
    REQUIRE(formatEntry(joinEntry) == "*** alice has joined #jak");
    REQUIRE(formatEntry(msgEntry) == "<bob> hello world");

    buffer.append(systemEntry);
    buffer.append(joinEntry);
    buffer.append(msgEntry);

    REQUIRE(buffer.entries() == std::vector<BufferEntry>{systemEntry, joinEntry, msgEntry});
    REQUIRE(buffer.formattedLines() == std::vector<std::string>{
                                           "*** Welcome to FakeIRC",
                                           "*** alice has joined #jak",
                                           "<bob> hello world",
                                       });
}

TEST_CASE("Session validates JOIN and PRIVMSG commands and state", "[join-privmsg][core]") {
    Session session(defaultIdentity());

    const auto disconnectedJoin = session.join(/*channel=*/"#jak");
    REQUIRE_FALSE(disconnectedJoin.has_value());
    REQUIRE(disconnectedJoin.error() == CommandError::NotRegistered);

    const auto disconnectedMsg = session.sendPrivmsg(/*target=*/"#jak", /*text=*/"hi");
    REQUIRE_FALSE(disconnectedMsg.has_value());
    REQUIRE(disconnectedMsg.error() == CommandError::NotRegistered);

    (void)session.onConnected();
    const auto registeringJoin = session.join(/*channel=*/"#jak");
    REQUIRE_FALSE(registeringJoin.has_value());
    REQUIRE(registeringJoin.error() == CommandError::NotRegistered);

    Session registered = makeRegisteredSession();
    const auto *statusBuffer = registered.buffer(/*target=*/"status");
    REQUIRE(statusBuffer != nullptr);
    REQUIRE(statusBuffer->formattedLines() == std::vector<std::string>{"*** Welcome to FakeIRC"});

    const std::vector<std::string> badChannels = {
        "",
        "#",
        "jak",
        "#bad chan",
        "#a,b",
        "#a\nb",
        "#a\x07"
        "b",
    };
    for (const auto &badChannel : badChannels) {
        const auto result = registered.join(badChannel);
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == CommandError::InvalidChannel);
    }

    const std::vector<std::string> badTargets = {"", "bad target", "a\nb"};
    for (const auto &badTarget : badTargets) {
        const auto result = registered.sendPrivmsg(badTarget, /*text=*/"hello");
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == CommandError::InvalidTarget);
    }

    const std::vector<std::string> badTexts = {
        "",
        "line1\nline2",
        "line1\rline2",
        std::string("a\0b", 3),
    };
    for (const auto &badText : badTexts) {
        const auto result = registered.sendPrivmsg(/*target=*/"#jak", badText);
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == CommandError::InvalidText);
    }
}

TEST_CASE("Session routes JOIN, channel PRIVMSG, direct PRIVMSG, and local echo",
          "[join-privmsg][core]") {
    Session session = makeRegisteredSession();

    const auto joinMsg = session.join(/*channel=*/"#Jak");
    REQUIRE(joinMsg.has_value());
    REQUIRE(*joinMsg == Message{{}, std::nullopt, "JOIN", {"#Jak"}});
    REQUIRE_FALSE(session.isJoined(/*channel=*/"#Jak"));

    (void)session.onMessage(Message{
        {},
        Prefix{"alice", "~a", "host"},
        "JOIN",
        {"#Jak"},
    });
    REQUIRE(session.isJoined(/*channel=*/"#Jak"));
    REQUIRE(session.isJoined(/*channel=*/"#jak"));
    REQUIRE(session.channels() == std::vector<std::string>{"#Jak"});

    (void)session.onMessage(Message{
        {},
        Prefix{"bob", "~b", "host"},
        "PRIVMSG",
        {"#jak", "hello channel"},
    });

    (void)session.onMessage(Message{
        {},
        Prefix{"carol", "~c", "host"},
        "PRIVMSG",
        {"ALICE", "psst"},
    });

    const auto outbound = session.sendPrivmsg(/*target=*/"#jak", /*text=*/"hi bob");
    REQUIRE(outbound.has_value());
    REQUIRE(*outbound == Message{{}, std::nullopt, "PRIVMSG", {"#jak", "hi bob"}});

    const auto *chanBuffer = session.buffer(/*target=*/"#jak");
    REQUIRE(chanBuffer != nullptr);
    REQUIRE(chanBuffer == session.buffer(/*target=*/"#Jak"));
    REQUIRE(chanBuffer->formattedLines() == std::vector<std::string>{
                                                "*** alice has joined #Jak",
                                                "<bob> hello channel",
                                                "<alice> hi bob",
                                            });

    const auto *dmBuffer = session.buffer(/*target=*/"carol");
    REQUIRE(dmBuffer != nullptr);
    REQUIRE(dmBuffer->formattedLines() == std::vector<std::string>{"<carol> psst"});

    session.onDisconnected();
    REQUIRE_FALSE(session.isJoined(/*channel=*/"#jak"));
    REQUIRE(session.channels().empty());
    REQUIRE(session.buffer(/*target=*/"#jak") != nullptr);
}

TEST_CASE("IrcClient joins channel, receives PRIVMSG, and sends PRIVMSG against FakeIrcServer",
          "[join-privmsg]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@host JOIN #jak"},
        SendLine{":bob!~b@host PRIVMSG #jak :hello world"},
        ExpectCommand{"PRIVMSG"},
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

    const auto joined = client.join(/*channel=*/"#jak");
    REQUIRE(joined.has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.channels() == std::vector<std::string>{"#jak"});
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/2, /*timeout=*/2000ms));
    REQUIRE(client.bufferLines(/*target=*/"#jak") == std::vector<std::string>{
                                                         "*** alice has joined #jak",
                                                         "<bob> hello world",
                                                     });

    server.sendLine(/*line=*/":bob!~b@host PRIVMSG #jak :second line");
    server.sendLine(/*line=*/":carol!~c@host PRIVMSG alice :psst");

    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/3, /*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"carol", /*count=*/1, /*timeout=*/2000ms));

    const auto sent = client.sendPrivmsg(/*target=*/"#jak", /*text=*/"hi bob");
    REQUIRE(sent.has_value());

    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(server.waitForReceivedCount(/*count=*/4, /*timeout=*/2000ms));

    const auto messages = server.receivedMessages();
    REQUIRE(messages.size() == 4);
    REQUIRE(messages[2].command == "JOIN");
    REQUIRE(messages[2].params == std::vector<std::string>{"#jak"});
    REQUIRE(messages[3].command == "PRIVMSG");
    REQUIRE(messages[3].params == std::vector<std::string>{"#jak", "hi bob"});

    REQUIRE(client.bufferLines(/*target=*/"#jak") == std::vector<std::string>{
                                                         "*** alice has joined #jak",
                                                         "<bob> hello world",
                                                         "<bob> second line",
                                                         "<alice> hi bob",
                                                     });
    REQUIRE(client.bufferLines(/*target=*/"carol") == std::vector<std::string>{"<carol> psst"});
    REQUIRE(client.bufferLines(/*target=*/"status") == std::vector<std::string>{"*** Welcome"});
}

TEST_CASE("IrcClient rejects join and sendPrivmsg while disconnected", "[join-privmsg]") {
    IrcClient client;

    const auto joinResult = client.join(/*channel=*/"#jak");
    REQUIRE_FALSE(joinResult.has_value());
    REQUIRE(joinResult.error() == CommandError::NotRegistered);

    const auto msgResult = client.sendPrivmsg(/*target=*/"#jak", /*text=*/"hello");
    REQUIRE_FALSE(msgResult.has_value());
    REQUIRE(msgResult.error() == CommandError::NotRegistered);

    REQUIRE(client.channels().empty());
    REQUIRE(client.bufferEntries(/*target=*/"#jak").empty());
    REQUIRE(client.bufferLines(/*target=*/"#jak").empty());
}
