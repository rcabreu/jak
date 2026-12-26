#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::ConnectError;
using irc::app::IrcClient;
using irc::core::ConnectionState;
using irc::core::Identity;
using irc::core::Session;
using irc::proto::Message;
using irc::proto::Prefix;
using jak::test::CloseConnection;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;
using jak::test::SendRaw;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

}

TEST_CASE("Session emits NICK and USER, answers PING, and registers on 001", "[connect][session]") {
    Session session(defaultIdentity());

    REQUIRE(session.state() == ConnectionState::Disconnected);
    REQUIRE(session.identity() == defaultIdentity());
    REQUIRE(session.serverName().empty());

    const auto handshake = session.onConnected();
    REQUIRE(session.state() == ConnectionState::Registering);
    REQUIRE(handshake.size() == 2);
    REQUIRE(handshake[0] == Message{{}, std::nullopt, "NICK", {"alice"}});
    REQUIRE(handshake[1] ==
            Message{{}, std::nullopt, "USER", {"alice", "0", "*", "Alice Example"}});

    const auto preRegPong = session.onMessage(Message{{}, std::nullopt, "PING", {"pre-reg"}});
    REQUIRE(session.state() == ConnectionState::Registering);
    REQUIRE(preRegPong == std::vector<Message>{Message{{}, std::nullopt, "PONG", {"pre-reg"}}});

    const auto ignored = session.onMessage(Message{{}, std::nullopt, "NOTICE", {"*", "checking"}});
    REQUIRE(ignored.empty());
    REQUIRE(session.state() == ConnectionState::Registering);

    const auto welcomeOut = session.onMessage(Message{
        {},
        Prefix{"fake.irc", std::nullopt, std::nullopt},
        "001",
        {"alice_", "Welcome to FakeIRC"},
    });
    REQUIRE(welcomeOut.empty());
    REQUIRE(session.state() == ConnectionState::Registered);
    REQUIRE(session.serverName() == "fake.irc");
    REQUIRE(session.identity().nick == "alice_");

    const auto multiParamPong =
        session.onMessage(Message{{}, std::nullopt, "PING", {"srv1", "srv2"}});
    REQUIRE(multiParamPong ==
            std::vector<Message>{Message{{}, std::nullopt, "PONG", {"srv1", "srv2"}}});

    session.onDisconnected();
    REQUIRE(session.state() == ConnectionState::Disconnected);
    session.onDisconnected();
    REQUIRE(session.state() == ConnectionState::Disconnected);
}

TEST_CASE("IrcClient connects, sends NICK/USER, registers, and answers PING", "[connect]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},      ExpectCommand{"USER"}, SendLine{":fake.irc 001 alice :Welcome"},
        SendLine{"PING :token-42"}, ExpectCommand{"PONG"},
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
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(server.waitForReceivedCount(/*count=*/3, /*timeout=*/2000ms));

    const auto messages = server.receivedMessages();
    REQUIRE(messages.size() == 3);
    REQUIRE(messages[0].command == "NICK");
    REQUIRE(messages[0].params == std::vector<std::string>{"alice"});
    REQUIRE(messages[1].command == "USER");
    REQUIRE(messages[1].params == std::vector<std::string>{"alice", "0", "*", "Alice Example"});
    REQUIRE(messages[2].command == "PONG");
    REQUIRE(messages[2].params == std::vector<std::string>{"token-42"});

    client.disconnect();
    REQUIRE(client.state() == ConnectionState::Disconnected);
}

TEST_CASE("IrcClient answers pre-welcome PING challenge before 001", "[connect]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{"PING :pre-reg-99"},
        ExpectCommand{"PONG"},
        SendLine{":fake.irc 001 alice :Welcome"},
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
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));

    const auto messages = server.receivedMessages();
    REQUIRE(messages.size() == 3);
    REQUIRE(messages[2].command == "PONG");
    REQUIRE(messages[2].params == std::vector<std::string>{"pre-reg-99"});
}

TEST_CASE("IrcClient handles fragmented server TCP writes cleanly", "[connect]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendRaw{":fake.irc 001 alice "},
        SendRaw{":Welcome\r\nPING :frag"},
        SendRaw{"-7\r\n"},
        ExpectCommand{"PONG"},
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
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));

    const auto messages = server.receivedMessages();
    REQUIRE(messages.size() == 3);
    REQUIRE(messages[2].command == "PONG");
    REQUIRE(messages[2].params == std::vector<std::string>{"frag-7"});
}

TEST_CASE("IrcClient transitions to Disconnected on server CloseConnection", "[connect]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        CloseConnection{},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    const auto connected = client.connect(ConnectConfig{
        server.host(),
        server.port(),
        defaultIdentity(),
    });
    REQUIRE(connected.has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));
    REQUIRE(client.state() == ConnectionState::Disconnected);
}

TEST_CASE("IrcClient rejects invalid configs and closed loopback ports", "[connect]") {
    IrcClient client;

    const std::vector<ConnectConfig> invalidConfigs = {
        ConnectConfig{"", 6667, defaultIdentity()},
        ConnectConfig{"127.0.0.1", 0, defaultIdentity()},
        ConnectConfig{"127.0.0.1", 6667, Identity{"", "u", "Real"}},
        ConnectConfig{"127.0.0.1", 6667, Identity{"nick", "", "Real"}},
        ConnectConfig{"127.0.0.1", 6667, Identity{"nick", "u", ""}},
    };
    for (const auto &cfg : invalidConfigs) {
        const auto result = client.connect(cfg);
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == ConnectError::InvalidConfig);
        REQUIRE(client.state() == ConnectionState::Disconnected);
    }

    std::uint16_t closedPort = 0;
    {
        FakeIrcServer ephemeral;
        closedPort = ephemeral.port();
        ephemeral.stop();
    }

    const auto refused = client.connect(ConnectConfig{
        "127.0.0.1",
        closedPort,
        defaultIdentity(),
    });
    REQUIRE_FALSE(refused.has_value());
    REQUIRE(refused.error() == ConnectError::ConnectFailed);
    REQUIRE(client.state() == ConnectionState::Disconnected);
}

TEST_CASE("IrcClient disconnect is idempotent and RAII cleanup never hangs", "[connect]") {
    IrcClient unusedClient;
    unusedClient.disconnect();
    unusedClient.disconnect();
    REQUIRE(unusedClient.state() == ConnectionState::Disconnected);

    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
    };
    FakeIrcServer server(std::move(script));
    {
        IrcClient client;
        const auto connected = client.connect(ConnectConfig{
            server.host(),
            server.port(),
            defaultIdentity(),
        });
        REQUIRE(connected.has_value());
        REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    }
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
}
