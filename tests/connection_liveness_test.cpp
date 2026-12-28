#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/session.hpp>
#include <irc/core/watchdog.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::ConnectError;
using irc::app::IrcClient;
using irc::core::ConnectionState;
using irc::core::ConnectionWatchdog;
using irc::core::Identity;
using irc::core::KeepaliveConfig;
using irc::core::Session;
using irc::core::WatchdogAction;
using irc::proto::Message;
using irc::proto::Prefix;
using irc::tui::renderToAnsi;
using irc::tui::renderToString;
using irc::tui::ViewportSize;
using irc::tui::ViewState;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::FakeServerOptions;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

bool containsSubstring(const std::vector<std::string> &lines, std::string_view needle) {
    for (const auto &line : lines) {
        if (line.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::size_t countSubstring(const std::vector<std::string> &lines, std::string_view needle) {
    std::size_t count = 0;
    for (const auto &line : lines) {
        if (line.find(needle) != std::string::npos) {
            ++count;
        }
    }
    return count;
}

void runSilentPeerTimeoutCase(bool useTls) {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        ExpectCommand{"PING"},
    };
    FakeIrcServer server(std::move(script), FakeServerOptions{useTls, "localhost"});

    std::mutex notifyMutex;
    std::condition_variable notifyCv;
    bool notifiedDisconnected = false;

    IrcClient client;
    client.setOnUpdate([&]() {
        if (client.state() == ConnectionState::Disconnected) {
            std::lock_guard lock(notifyMutex);
            notifiedDisconnected = true;
            notifyCv.notify_all();
        }
    });

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.autoJoin = {"#jak"};
    config.keepalive = KeepaliveConfig{120ms, 120ms};
    if (useTls) {
        config.tls.enabled = true;
        config.tls.verifyPeer = true;
        config.tls.caCertPem = server.certPem();
        config.tls.serverName = "localhost";
    }

    REQUIRE(client.connect(config).has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.state() == ConnectionState::Registered);

    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));
    {
        std::unique_lock lock(notifyMutex);
        REQUIRE(
            notifyCv.wait_for(lock, /*rel_time=*/2000ms, [&]() { return notifiedDisconnected; }));
    }

    bool sawKeepalivePing = false;
    for (const auto &msg : server.receivedMessages()) {
        if (msg.command == "PING" && msg.params.size() == 1 && msg.params[0] == "jak-keepalive-1") {
            sawKeepalivePing = true;
        }
    }
    REQUIRE(sawKeepalivePing);

    const ViewState view = client.viewState(/*clockText=*/"12:00");
    REQUIRE(view.connectionState == ConnectionState::Disconnected);
    REQUIRE(renderToString(view, ViewportSize{80, 8}).find("[disconnected]") != std::string::npos);

    const auto statusLines = client.bufferLines(/*target=*/"status");
    const auto channelLines = client.bufferLines(/*target=*/"#jak");
    REQUIRE(containsSubstring(statusLines, /*needle=*/"Disconnected from server (Ping timeout)"));
    REQUIRE(containsSubstring(channelLines, /*needle=*/"Disconnected from server (Ping timeout)"));

    client.setOnUpdate({});
}

}

TEST_CASE("ConnectionWatchdog drives client PING probes and detects silent timeouts",
          "[liveness][core]") {
    const KeepaliveConfig defaults;
    REQUIRE(defaults.pingInterval == 60000ms);
    REQUIRE(defaults.pongTimeout == 30000ms);
    REQUIRE(defaults.enabled());
    REQUIRE(defaults.valid());

    const KeepaliveConfig disabled{0ms, 0ms};
    REQUIRE_FALSE(disabled.enabled());
    REQUIRE(disabled.valid());

    REQUIRE_FALSE(KeepaliveConfig{1000ms, 0ms}.valid());
    REQUIRE_FALSE(KeepaliveConfig{0ms, 1000ms}.valid());
    REQUIRE_FALSE(KeepaliveConfig{-1ms, 1000ms}.valid());

    const auto base = std::chrono::steady_clock::time_point{};

    ConnectionWatchdog disabledWatchdog(disabled);
    disabledWatchdog.start(base);
    REQUIRE_FALSE(disabledWatchdog.active());
    REQUIRE(disabledWatchdog.poll(base + 120000ms).action == WatchdogAction::None);

    ConnectionWatchdog watchdog(KeepaliveConfig{1000ms, 500ms});
    watchdog.start(base);
    REQUIRE(watchdog.active());
    REQUIRE(watchdog.nextDeadline() == base + 1000ms);

    const auto beforePing = watchdog.poll(base + 999ms);
    REQUIRE(beforePing.action == WatchdogAction::None);
    REQUIRE(beforePing.nextDeadline == base + 1000ms);

    const auto firstPing = watchdog.poll(base + 1000ms);
    REQUIRE(firstPing.action == WatchdogAction::SendPing);
    REQUIRE(firstPing.token == "jak-keepalive-1");
    REQUIRE(firstPing.nextDeadline == base + 1500ms);

    watchdog.onActivity(base + 1200ms);
    REQUIRE(watchdog.nextDeadline() == base + 2200ms);
    REQUIRE(watchdog.poll(base + 1600ms).action == WatchdogAction::None);

    const auto secondPing = watchdog.poll(base + 2200ms);
    REQUIRE(secondPing.action == WatchdogAction::SendPing);
    REQUIRE(secondPing.token == "jak-keepalive-2");
    REQUIRE(secondPing.nextDeadline == base + 2700ms);

    REQUIRE(watchdog.poll(base + 2699ms).action == WatchdogAction::None);

    const auto timedOut = watchdog.poll(base + 2700ms);
    REQUIRE(timedOut.action == WatchdogAction::TimedOut);
    REQUIRE_FALSE(watchdog.active());
    REQUIRE_FALSE(watchdog.nextDeadline().has_value());

    watchdog.start(base + 3000ms);
    REQUIRE(watchdog.active());
    watchdog.stop();
    REQUIRE_FALSE(watchdog.active());
    REQUIRE(watchdog.poll(base + 10000ms).action == WatchdogAction::None);
}

TEST_CASE("Session surfaces ERROR and disconnect notices in active channel window",
          "[liveness][core]") {
    Session session(defaultIdentity());
    (void)session.onConnected();
    (void)session.onMessage(
        Message{{}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "001", {"alice", "Welcome"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    REQUIRE(session.activeWindow().target == "#jak");

    (void)session.onMessage(
        Message{{}, std::nullopt, "ERROR", {"Closing Link: alice (Ping timeout)"}});
    REQUIRE(session.state() == ConnectionState::Registered);
    REQUIRE(session.takeServerErrorReason() == "Closing Link: alice (Ping timeout)");
    REQUIRE_FALSE(session.takeServerErrorReason().has_value());

    REQUIRE(containsSubstring(session.buffer(/*target=*/"status")->formattedLines(),
                              /*needle=*/"ERROR: Closing Link: alice (Ping timeout)"));
    REQUIRE(containsSubstring(session.buffer(/*target=*/"#jak")->formattedLines(),
                              /*needle=*/"ERROR: Closing Link: alice (Ping timeout)"));

    session.onDisconnected(/*reason=*/"Ping timeout");
    REQUIRE(session.state() == ConnectionState::Disconnected);
    REQUIRE(containsSubstring(session.buffer(/*target=*/"status")->formattedLines(),
                              /*needle=*/"Disconnected from server (Ping timeout)"));
    REQUIRE(containsSubstring(session.buffer(/*target=*/"#jak")->formattedLines(),
                              /*needle=*/"Disconnected from server (Ping timeout)"));
    REQUIRE(session.windows().front().hasActivity);

    Session statusOnlySession(defaultIdentity());
    (void)statusOnlySession.onConnected();
    statusOnlySession.onDisconnected(/*reason=*/"End of file");
    REQUIRE(countSubstring(statusOnlySession.buffer(/*target=*/"status")->formattedLines(),
                           /*needle=*/"Disconnected from server (End of file)") == 1);
}

TEST_CASE("TUI highlights disconnected status segment in red while preserving plain text",
          "[liveness][tui]") {
    ViewState state;
    state.clockText = "12:00";
    state.nick = "alice";
    state.windowNumber = 2;
    state.activeTarget = "#jak";
    state.serverName = "fake.irc";
    state.connectionState = ConnectionState::Registered;

    const std::string registeredAnsi = renderToAnsi(state, ViewportSize{80, 5});

    state.connectionState = ConnectionState::Disconnected;
    const std::string disconnectedPlain = renderToString(state, ViewportSize{80, 5});
    const std::string disconnectedAnsi = renderToAnsi(state, ViewportSize{80, 5});

    REQUIRE(disconnectedPlain.find("[disconnected]") != std::string::npos);
    REQUIRE(disconnectedAnsi != registeredAnsi);
    const bool hasRedBackground = disconnectedAnsi.find("41m") != std::string::npos ||
                                  disconnectedAnsi.find(";41;") != std::string::npos;
    REQUIRE(hasRedBackground);
}

TEST_CASE("IrcClient detects half-open silent peer via keepalive watchdog over TCP and TLS",
          "[liveness]") {
    SECTION("Plain TCP") { runSilentPeerTimeoutCase(/*useTls=*/false); }
    SECTION("TLS") { runSilentPeerTimeoutCase(/*useTls=*/true); }
}

TEST_CASE("IrcClient stays registered across multiple healthy keepalive PING/PONG cycles",
          "[liveness]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"PING"},
        SendLine{":fake.irc PONG fake.irc :jak-keepalive-1"},
        ExpectCommand{"PING"},
        SendLine{":fake.irc PONG fake.irc :jak-keepalive-2"},
        ExpectCommand{"QUIT"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.keepalive = KeepaliveConfig{100ms, 250ms};

    REQUIRE(client.connect(config).has_value());
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(server.waitForReceivedCount(/*count=*/4, /*timeout=*/2000ms));
    REQUIRE(client.state() == ConnectionState::Registered);

    REQUIRE(client.executeInput(/*input=*/"/quit bye").has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));
}

TEST_CASE("IrcClient closes immediately on server ERROR even when TCP stays open", "[liveness]") {
    IrcClient invalidClient;
    ConnectConfig badKeepalive;
    badKeepalive.host = "127.0.0.1";
    badKeepalive.port = 6667;
    badKeepalive.identity = defaultIdentity();
    badKeepalive.keepalive = KeepaliveConfig{100ms, 0ms};
    const auto invalidResult = invalidClient.connect(badKeepalive);
    REQUIRE_FALSE(invalidResult.has_value());
    REQUIRE(invalidResult.error() == ConnectError::InvalidConfig);

    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        SendLine{"ERROR :Closing Link: alice (Killed)"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient client;

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.autoJoin = {"#jak"};

    REQUIRE(client.connect(config).has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));

    const auto statusLines = client.bufferLines(/*target=*/"status");
    const auto channelLines = client.bufferLines(/*target=*/"#jak");
    REQUIRE(containsSubstring(statusLines, /*needle=*/"ERROR: Closing Link: alice (Killed)"));
    REQUIRE(containsSubstring(channelLines, /*needle=*/"ERROR: Closing Link: alice (Killed)"));
    REQUIRE(
        containsSubstring(statusLines,
                          /*needle=*/"Disconnected from server (Closing Link: alice (Killed))"));
    REQUIRE(
        containsSubstring(channelLines,
                          /*needle=*/"Disconnected from server (Closing Link: alice (Killed))"));
}
