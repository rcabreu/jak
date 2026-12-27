#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/sasl.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::ConnectError;
using irc::app::IrcClient;
using irc::app::TlsConfig;
using irc::core::base64Encode;
using irc::core::chunkSaslPayload;
using irc::core::ConnectionState;
using irc::core::encodeSaslPlain;
using irc::core::Identity;
using irc::core::SaslCredentials;
using irc::core::SaslState;
using irc::core::Session;
using irc::proto::Message;
using irc::proto::Prefix;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::FakeServerOptions;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

Prefix serverPrefix() { return Prefix{"fake.irc", std::nullopt, std::nullopt}; }

}

TEST_CASE("SASL PLAIN codec matches RFC 4648 and IRCv3 SASL 3.1 vectors", "[tls-sasl][core]") {
    REQUIRE(base64Encode(/*input=*/"") == "");
    REQUIRE(base64Encode(/*input=*/"f") == "Zg==");
    REQUIRE(base64Encode(/*input=*/"fo") == "Zm8=");
    REQUIRE(base64Encode(/*input=*/"foo") == "Zm9v");
    REQUIRE(base64Encode(/*input=*/"foob") == "Zm9vYg==");
    REQUIRE(base64Encode(/*input=*/"fooba") == "Zm9vYmE=");
    REQUIRE(base64Encode(/*input=*/"foobar") == "Zm9vYmFy");

    REQUIRE(encodeSaslPlain(SaslCredentials{"alice", "secret", ""}) == "AGFsaWNlAHNlY3JldA==");
    REQUIRE(encodeSaslPlain(SaslCredentials{"jilles", "sesame", "jilles"}) ==
            "amlsbGVzAGppbGxlcwBzZXNhbWU=");

    REQUIRE(chunkSaslPayload(/*encoded=*/"") == std::vector<std::string>{"+"});
    REQUIRE(chunkSaslPayload(/*encoded=*/"AGFsaWNlAHNlY3JldA==") ==
            std::vector<std::string>{"AGFsaWNlAHNlY3JldA=="});

    const std::string exact400(400, 'A');
    REQUIRE(chunkSaslPayload(exact400) == std::vector<std::string>{exact400, "+"});

    const std::string over400(405, 'B');
    REQUIRE(chunkSaslPayload(over400) == std::vector<std::string>{std::string(400, 'B'), "BBBBB"});
}

TEST_CASE("Session runs CAP LS/REQ/ACK and SASL PLAIN state machine", "[tls-sasl][core]") {
    SECTION("Disabled SASL preserves plain NICK/USER registration") {
        Session session(defaultIdentity());
        REQUIRE(session.saslState() == SaslState::Disabled);
        const auto handshake = session.onConnected();
        REQUIRE(handshake.size() == 2);
        REQUIRE(handshake[0].command == "NICK");
        REQUIRE(handshake[1].command == "USER");
    }

    SECTION("Multiline CAP LS and SASL PLAIN succeed and finish with CAP END") {
        Session session(defaultIdentity(), SaslCredentials{"alice", "secret", ""});
        const auto handshake = session.onConnected();
        REQUIRE(session.saslState() == SaslState::NegotiatingCap);
        REQUIRE(handshake.size() == 3);
        REQUIRE(handshake[0] == Message{{}, std::nullopt, "CAP", {"LS", "302"}});
        REQUIRE(handshake[1].command == "NICK");
        REQUIRE(handshake[2].command == "USER");

        const auto lsPart1 = session.onMessage(
            Message{{}, serverPrefix(), "CAP", {"*", "LS", "*", "multi-prefix away-notify"}});
        REQUIRE(lsPart1.empty());
        REQUIRE(session.saslState() == SaslState::NegotiatingCap);

        const auto lsPart2 = session.onMessage(
            Message{{}, serverPrefix(), "CAP", {"*", "LS", "sasl=PLAIN,EXTERNAL cap-notify"}});
        REQUIRE(lsPart2 == std::vector<Message>{Message{{}, std::nullopt, "CAP", {"REQ", "sasl"}}});

        const auto ackReplies =
            session.onMessage(Message{{}, serverPrefix(), "CAP", {"*", "ACK", "sasl"}});
        REQUIRE(session.saslState() == SaslState::Authenticating);
        REQUIRE(ackReplies ==
                std::vector<Message>{Message{{}, std::nullopt, "AUTHENTICATE", {"PLAIN"}}});

        const auto authReplies =
            session.onMessage(Message{{}, std::nullopt, "AUTHENTICATE", {"+"}});
        REQUIRE(authReplies == std::vector<Message>{Message{
                                   {}, std::nullopt, "AUTHENTICATE", {"AGFsaWNlAHNlY3JldA=="}}});

        const auto loggedIn = session.onMessage(
            Message{{}, serverPrefix(), "900", {"alice", "alice!~a@h", "alice", "Logged in"}});
        REQUIRE(loggedIn.empty());

        const auto success = session.onMessage(
            Message{{}, serverPrefix(), "903", {"alice", "SASL authentication successful"}});
        REQUIRE(session.saslState() == SaslState::Succeeded);
        REQUIRE(success == std::vector<Message>{Message{{}, std::nullopt, "CAP", {"END"}}});

        (void)session.onMessage(Message{{}, serverPrefix(), "001", {"alice", "Welcome"}});
        REQUIRE(session.state() == ConnectionState::Registered);
        REQUIRE(session.saslState() == SaslState::Succeeded);
    }

    SECTION("904 failure sends CAP END and preserves Failed state across disconnect") {
        Session session(defaultIdentity(), SaslCredentials{"alice", "badpass", ""});
        (void)session.onConnected();
        (void)session.onMessage(Message{{}, serverPrefix(), "CAP", {"*", "LS", "sasl"}});
        (void)session.onMessage(Message{{}, serverPrefix(), "CAP", {"*", "ACK", "sasl"}});
        (void)session.onMessage(Message{{}, std::nullopt, "AUTHENTICATE", {"+"}});

        const auto failReplies = session.onMessage(
            Message{{}, serverPrefix(), "904", {"alice", "SASL authentication failed"}});
        REQUIRE(session.saslState() == SaslState::Failed);
        REQUIRE(failReplies == std::vector<Message>{Message{{}, std::nullopt, "CAP", {"END"}}});

        session.onDisconnected();
        REQUIRE(session.saslState() == SaslState::Failed);
    }

    SECTION("Missing sasl capability or CAP NAK falls back with CAP END") {
        Session noSasl(defaultIdentity(), SaslCredentials{"alice", "secret", ""});
        (void)noSasl.onConnected();
        const auto missingReplies =
            noSasl.onMessage(Message{{}, serverPrefix(), "CAP", {"*", "LS", "multi-prefix"}});
        REQUIRE(noSasl.saslState() == SaslState::Failed);
        REQUIRE(missingReplies == std::vector<Message>{Message{{}, std::nullopt, "CAP", {"END"}}});

        Session nakSasl(defaultIdentity(), SaslCredentials{"alice", "secret", ""});
        (void)nakSasl.onConnected();
        (void)nakSasl.onMessage(Message{{}, serverPrefix(), "CAP", {"*", "LS", "sasl"}});
        const auto nakReplies =
            nakSasl.onMessage(Message{{}, serverPrefix(), "CAP", {"*", "NAK", "sasl"}});
        REQUIRE(nakSasl.saslState() == SaslState::Failed);
        REQUIRE(nakReplies == std::vector<Message>{Message{{}, std::nullopt, "CAP", {"END"}}});
    }
}

TEST_CASE("IrcClient connects over TLS with SASL PLAIN against FakeIrcServer", "[tls-sasl]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"CAP"},
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc CAP * LS :multi-prefix sasl=PLAIN"},
        ExpectCommand{"CAP"},
        SendLine{":fake.irc CAP * ACK :sasl"},
        ExpectCommand{"AUTHENTICATE"},
        SendLine{"AUTHENTICATE +"},
        ExpectCommand{"AUTHENTICATE"},
        SendLine{":fake.irc 900 alice alice!~a@h alice :You are now logged in as alice"},
        SendLine{":fake.irc 903 alice :SASL authentication successful"},
        ExpectCommand{"CAP"},
        SendLine{":fake.irc 001 alice :Welcome to TLS FakeIRC"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        ExpectCommand{"PRIVMSG"},
        SendLine{":bob!~b@h PRIVMSG #jak :encrypted hello"},
    };
    FakeIrcServer server(std::move(script), FakeServerOptions{true, "localhost"});
    REQUIRE_FALSE(server.certPem().empty());

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.tls.enabled = true;
    config.tls.verifyPeer = true;
    config.tls.caCertPem = server.certPem();
    config.sasl = SaslCredentials{"alice", "secret", ""};

    IrcClient client;
    const auto connected = client.connect(config);
    REQUIRE(connected.has_value());
    REQUIRE(client.isTls());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(client.saslState() == SaslState::Succeeded);

    REQUIRE(client.join(/*channel=*/"#jak").has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.sendPrivmsg(/*target=*/"#jak", /*text=*/"hello tls").has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/3, /*timeout=*/2000ms));

    const auto lines = client.bufferLines(/*target=*/"#jak");
    REQUIRE(lines.back() == "<bob> encrypted hello");

    bool sawEncodedPayload = false;
    for (const auto &msg : server.receivedMessages()) {
        if (msg.command == "AUTHENTICATE" && msg.params.size() == 1 &&
            msg.params[0] == "AGFsaWNlAHNlY3JldA==") {
            sawEncodedPayload = true;
        }
    }
    REQUIRE(sawEncodedPayload);
}

TEST_CASE("IrcClient enforces TLS certificate and hostname verification and config rules",
          "[tls-sasl]") {
    SECTION("Rejects invalid SASL credentials and malformed CA PEM") {
        IrcClient client;

        ConnectConfig badSasl;
        badSasl.host = "127.0.0.1";
        badSasl.port = 6697;
        badSasl.identity = defaultIdentity();
        badSasl.sasl = SaslCredentials{"alice", "", ""};
        const auto badSaslResult = client.connect(badSasl);
        REQUIRE_FALSE(badSaslResult.has_value());
        REQUIRE(badSaslResult.error() == ConnectError::InvalidConfig);

        ConnectConfig badPem;
        badPem.host = "127.0.0.1";
        badPem.port = 6697;
        badPem.identity = defaultIdentity();
        badPem.tls.enabled = true;
        badPem.tls.verifyPeer = true;
        badPem.tls.caCertPem = "not a valid certificate";
        const auto badPemResult = client.connect(badPem);
        REQUIRE_FALSE(badPemResult.has_value());
        REQUIRE(badPemResult.error() == ConnectError::TlsConfigFailed);
    }

    SECTION("Rejects untrusted certificate when verifyPeer is true") {
        FakeIrcServer targetServer({}, FakeServerOptions{true, "localhost"});
        FakeIrcServer otherServer({}, FakeServerOptions{true, "localhost"});

        ConnectConfig config;
        config.host = targetServer.host();
        config.port = targetServer.port();
        config.identity = defaultIdentity();
        config.tls.enabled = true;
        config.tls.verifyPeer = true;
        config.tls.caCertPem = otherServer.certPem();

        IrcClient client;
        const auto result = client.connect(config);
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == ConnectError::TlsHandshakeFailed);
        REQUIRE(client.state() == ConnectionState::Disconnected);
    }

    SECTION("Rejects hostname mismatch when serverName does not match certificate") {
        FakeIrcServer server({}, FakeServerOptions{true, "localhost"});

        ConnectConfig config;
        config.host = server.host();
        config.port = server.port();
        config.identity = defaultIdentity();
        config.tls.enabled = true;
        config.tls.verifyPeer = true;
        config.tls.caCertPem = server.certPem();
        config.tls.serverName = "wrong.example";

        IrcClient client;
        const auto result = client.connect(config);
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == ConnectError::TlsHandshakeFailed);
        REQUIRE(client.state() == ConnectionState::Disconnected);
    }

    SECTION("Allows self-signed certificate when verifyPeer is false") {
        std::vector<ScriptStep> script = {
            ExpectCommand{"NICK"},
            ExpectCommand{"USER"},
            SendLine{":fake.irc 001 alice :Welcome"},
        };
        FakeIrcServer server(std::move(script), FakeServerOptions{true, "localhost"});

        ConnectConfig config;
        config.host = server.host();
        config.port = server.port();
        config.identity = defaultIdentity();
        config.tls.enabled = true;
        config.tls.verifyPeer = false;

        IrcClient client;
        const auto result = client.connect(config);
        REQUIRE(result.has_value());
        REQUIRE(client.isTls());
        REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
        REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    }
}

TEST_CASE("IrcClient handles SASL 904 failure over TLS without hanging", "[tls-sasl]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"CAP"},          ExpectCommand{"NICK"},
        ExpectCommand{"USER"},         SendLine{":fake.irc CAP * LS :sasl"},
        ExpectCommand{"CAP"},          SendLine{":fake.irc CAP * ACK :sasl"},
        ExpectCommand{"AUTHENTICATE"}, SendLine{"AUTHENTICATE +"},
        ExpectCommand{"AUTHENTICATE"}, SendLine{":fake.irc 904 alice :SASL authentication failed"},
        ExpectCommand{"CAP"},          SendLine{":fake.irc 001 alice :Welcome anyway"},
    };
    FakeIrcServer server(std::move(script), FakeServerOptions{true, "localhost"});

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.tls.enabled = true;
    config.tls.verifyPeer = true;
    config.tls.caCertPem = server.certPem();
    config.sasl = SaslCredentials{"alice", "wrongpass", ""};

    IrcClient client;
    REQUIRE(client.connect(config).has_value());
    REQUIRE(client.isTls());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(client.saslState() == SaslState::Failed);
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
}
