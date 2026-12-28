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
#include <irc/core/buffer.hpp>
#include <irc/core/mention.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::IrcClient;
using irc::core::BufferEntry;
using irc::core::ConnectionState;
using irc::core::containsNickMention;
using irc::core::EntryKind;
using irc::core::Identity;
using irc::core::MentionTracker;
using irc::core::Session;
using irc::proto::Message;
using irc::proto::Prefix;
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

Session makeTwoChannelSession() {
    Session session(defaultIdentity());
    (void)session.onConnected();
    (void)session.onMessage(
        Message{{}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "001", {"alice", "Welcome"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#dev"}});
    return session;
}

}

TEST_CASE("containsNickMention matches whole IRC nicknames case-insensitively",
          "[mention-alert][core]") {
    REQUIRE(containsNickMention(/*text=*/"alice", /*nick=*/"alice"));
    REQUIRE(containsNickMention(/*text=*/"ALICE: hello there", /*nick=*/"alice"));
    REQUIRE(containsNickMention(/*text=*/"hey alice!", /*nick=*/"alice"));
    REQUIRE(containsNickMention(/*text=*/"@Alice check this", /*nick=*/"alice"));
    REQUIRE(containsNickMention(/*text=*/"hi (alice)", /*nick=*/"alice"));
    REQUIRE(containsNickMention(/*text=*/"ping kojak_ now", /*nick=*/"KojAK_"));
    REQUIRE(containsNickMention(/*text=*/"hello, alice?", /*nick=*/"alice"));

    REQUIRE_FALSE(containsNickMention(/*text=*/"", /*nick=*/"alice"));
    REQUIRE_FALSE(containsNickMention(/*text=*/"hello alice", /*nick=*/""));
    REQUIRE_FALSE(containsNickMention(/*text=*/"malice is here", /*nick=*/"alice"));
    REQUIRE_FALSE(containsNickMention(/*text=*/"alice123 joined", /*nick=*/"alice"));
    REQUIRE_FALSE(containsNickMention(/*text=*/"alice_bot said hi", /*nick=*/"alice"));
    REQUIRE_FALSE(containsNickMention(/*text=*/"alice-dev ping", /*nick=*/"alice"));
    REQUIRE_FALSE(containsNickMention(/*text=*/"alice[away] brb", /*nick=*/"alice"));
}

TEST_CASE("MentionTracker enforces 5-second first-wins lock across overlapping pings",
          "[mention-alert][core]") {
    REQUIRE(MentionTracker::defaultDuration == 5000ms);

    MentionTracker tracker;
    const auto base = std::chrono::steady_clock::time_point{};

    REQUIRE_FALSE(tracker.activeChannel(base).has_value());
    REQUIRE(tracker.record(/*channel=*/"#jak", base));
    REQUIRE(tracker.activeChannel(base) == "#jak");
    REQUIRE(tracker.activeChannel(base + 4999ms) == "#jak");
    REQUIRE(tracker.activeExpiresAt(base) == base + 5000ms);

    REQUIRE_FALSE(tracker.record(/*channel=*/"#dev", base + 1000ms));
    REQUIRE(tracker.activeChannel(base + 1000ms) == "#jak");
    REQUIRE(tracker.activeExpiresAt(base + 1000ms) == base + 5000ms);

    REQUIRE_FALSE(tracker.record(/*channel=*/"#cpp", base + 3000ms));
    REQUIRE(tracker.activeChannel(base + 4999ms) == "#jak");

    REQUIRE_FALSE(tracker.activeChannel(base + 5000ms).has_value());
    REQUIRE_FALSE(tracker.activeAlert(base + 5000ms).has_value());

    REQUIRE(tracker.record(/*channel=*/"#dev", base + 5000ms));
    REQUIRE(tracker.activeChannel(base + 5000ms) == "#dev");
    REQUIRE(tracker.activeExpiresAt(base + 5000ms) == base + 10000ms);

    REQUIRE_FALSE(tracker.record(/*channel=*/"", base + 10000ms));

    tracker.clear();
    REQUIRE_FALSE(tracker.activeChannel(base + 5001ms).has_value());
}

TEST_CASE("Session detects channel mentions in PRIVMSG and ACTION and ignores self-messages",
          "[mention-alert][core]") {
    Session session = makeTwoChannelSession();

    (void)session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"#jak", "hello everyone"}});
    REQUIRE_FALSE(session.takeMentionChannel().has_value());

    (void)session.onMessage(
        Message{{}, Prefix{"alice", "~a", "h"}, "PRIVMSG", {"#jak", "alice talking to self"}});
    REQUIRE_FALSE(session.takeMentionChannel().has_value());

    (void)session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"#jak", "hey ALICE, ready?"}});
    REQUIRE(session.takeMentionChannel() == "#jak");
    REQUIRE_FALSE(session.takeMentionChannel().has_value());

    (void)session.onMessage(Message{{},
                                    Prefix{"carol", "~c", "h"},
                                    "PRIVMSG",
                                    {"#dev", "\x01"
                                             "ACTION pokes alice!\x01"}});
    REQUIRE(session.takeMentionChannel() == "#dev");

    (void)session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"alice", "alice in pm"}});
    REQUIRE_FALSE(session.takeMentionChannel().has_value());

    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "NICK", {"alice2"}});
    (void)session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"#jak", "alice old nick"}});
    REQUIRE_FALSE(session.takeMentionChannel().has_value());
    (void)session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"#jak", "alice2: new nick"}});
    REQUIRE(session.takeMentionChannel() == "#jak");

    (void)session.onMessage(
        Message{{}, Prefix{"bob", "~b", "h"}, "PRIVMSG", {"#jak", "alice2 first"}});
    (void)session.onMessage(
        Message{{}, Prefix{"carol", "~c", "h"}, "PRIVMSG", {"#dev", "alice2 second"}});
    REQUIRE(session.takeMentionChannel() == "#jak");
    REQUIRE_FALSE(session.takeMentionChannel().has_value());
}

TEST_CASE("TUI renders orange mention badge on the status bar", "[mention-alert][tui]") {
    ViewState state;
    state.clockText = "12:00";
    state.nick = "alice";
    state.windowNumber = 3;
    state.activeTarget = "#dev";
    state.serverName = "fake.irc";
    state.connectionState = ConnectionState::Registered;
    for (int i = 1; i <= 6; ++i) {
        state.entries.push_back(
            BufferEntry{EntryKind::Message, "u" + std::to_string(i), "msg-" + std::to_string(i)});
    }

    const std::string baselinePlain = renderToString(state, ViewportSize{80, 5});
    const std::string baselineAnsi = renderToAnsi(state, ViewportSize{80, 5});
    REQUIRE(baselinePlain.find("[PING") == std::string::npos);

    state.mentionChannel = "#jak";
    const std::string pingPlain = renderToString(state, ViewportSize{80, 5});
    const std::string pingAnsi = renderToAnsi(state, ViewportSize{80, 5});
    REQUIRE(pingPlain.find("[PING #jak]") != std::string::npos);
    REQUIRE(pingAnsi != baselineAnsi);
    const bool hasHighlightBackground = pingAnsi.find("48;5;208") != std::string::npos ||
                                        pingAnsi.find("48;2;") != std::string::npos ||
                                        pingAnsi.find("43m") != std::string::npos;
    REQUIRE(hasHighlightBackground);

    state.scrollOffset = 2;
    const std::string bothPlain = renderToString(state, ViewportSize{80, 5});
    REQUIRE(bothPlain.find("[PING #jak]") != std::string::npos);
    REQUIRE(bothPlain.find("[+2]") != std::string::npos);
}

TEST_CASE("IrcClient enforces first-wins mention alert, auto-expires via timer, and accepts "
          "post-expiry ping",
          "[mention-alert]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        SendLine{":alice!~a@h JOIN #dev"},
        SendLine{":bob!~b@h PRIVMSG #jak :hey alice, check #jak"},
        SendLine{":carol!~c@h PRIVMSG #dev :alice: look over here"},
        ExpectCommand{"PRIVMSG"},
        SendLine{":carol!~c@h PRIVMSG #dev :alice are you back?"},
    };
    FakeIrcServer server(std::move(script));

    std::mutex notifyMutex;
    std::condition_variable notifyCv;
    bool sawMention = false;
    bool clearedAfterMention = false;

    IrcClient client;
    client.setOnUpdate([&]() {
        const bool hasMention = client.activeMentionChannel().has_value();
        std::lock_guard lock(notifyMutex);
        if (hasMention) {
            sawMention = true;
        } else if (sawMention) {
            clearedAfterMention = true;
            notifyCv.notify_all();
        }
    });

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.autoJoin = {"#jak", "#dev"};
    config.mentionDuration = 350ms;

    REQUIRE(client.connect(config).has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.waitForJoined(/*channel=*/"#dev", /*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#dev", /*count=*/2, /*timeout=*/2000ms));

    REQUIRE(client.activeMentionChannel() == "#jak");
    const ViewState activeView = client.viewState(/*clockText=*/"12:00");
    REQUIRE(activeView.mentionChannel == "#jak");
    const std::string activeFrame = renderToString(activeView, ViewportSize{80, 8});
    REQUIRE(activeFrame.find("[PING #jak]") != std::string::npos);
    REQUIRE(activeFrame.find("[PING #dev]") == std::string::npos);

    {
        std::unique_lock lock(notifyMutex);
        REQUIRE(
            notifyCv.wait_for(lock, /*rel_time=*/2000ms, [&]() { return clearedAfterMention; }));
    }
    REQUIRE_FALSE(client.activeMentionChannel().has_value());
    const std::string clearedFrame =
        renderToString(client.viewState(/*clockText=*/"12:00"), ViewportSize{80, 8});
    REQUIRE(clearedFrame.find("[PING #jak]") == std::string::npos);

    REQUIRE(client.executeInput(/*input=*/"ready").has_value());
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#dev", /*count=*/4, /*timeout=*/2000ms));

    REQUIRE(client.activeMentionChannel() == "#dev");
    const std::string secondFrame =
        renderToString(client.viewState(/*clockText=*/"12:00"), ViewportSize{80, 8});
    REQUIRE(secondFrame.find("[PING #dev]") != std::string::npos);

    client.setOnUpdate({});
}
