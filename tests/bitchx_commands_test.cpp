#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/cli.hpp>
#include <irc/app/client.hpp>
#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/controller.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::dispatchUiAction;
using irc::app::IrcClient;
using irc::core::AwayCommand;
using irc::core::BanCommand;
using irc::core::ConnectionState;
using irc::core::DevoiceCommand;
using irc::core::DisconnectCommand;
using irc::core::DnsCommand;
using irc::core::DnsLookupRequest;
using irc::core::extractUserhostHost;
using irc::core::Identity;
using irc::core::InputError;
using irc::core::isHostnameOrAddress;
using irc::core::KickBanCommand;
using irc::core::KickCommand;
using irc::core::ListCommand;
using irc::core::NickCommand;
using irc::core::parseUserCommand;
using irc::core::ServerCommand;
using irc::core::Session;
using irc::core::UserCommand;
using irc::core::VoiceCommand;
using irc::proto::Message;
using irc::proto::Prefix;
using irc::tui::UiAction;
using irc::tui::UiActionKind;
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

bool containsSubstring(const std::vector<std::string> &lines, std::string_view needle) {
    for (const auto &line : lines) {
        if (line.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}

TEST_CASE("parseUserCommand parses BitchX commands and rejects missing arguments",
          "[bitchx-commands][core]") {
    struct ValidCase {
        std::string input;
        UserCommand expected;
    };

    const std::vector<ValidCase> validCases = {
        {"/server irc.libera.chat", ServerCommand{"irc.libera.chat", std::nullopt, false}},
        {"/SERVER irc.libera.chat 6668", ServerCommand{"irc.libera.chat", 6668, false}},
        {"/server irc.libera.chat:6668", ServerCommand{"irc.libera.chat", 6668, false}},
        {"/server irc.libera.chat +6697", ServerCommand{"irc.libera.chat", 6697, true}},
        {"/server irc.libera.chat:+6697", ServerCommand{"irc.libera.chat", 6697, true}},
        {"/disconnect", DisconnectCommand{std::nullopt}},
        {"/DISCONNECT taking a break", DisconnectCommand{"taking a break"}},
        {"/away", AwayCommand{std::nullopt}},
        {"/away Gone to lunch", AwayCommand{"Gone to lunch"}},
        {"/back", AwayCommand{std::nullopt}},
        {"/BACK", AwayCommand{std::nullopt}},
        {"/list", ListCommand{std::nullopt}},
        {"/LIST #cpp", ListCommand{"#cpp"}},
        {"/dns bob", DnsCommand{"bob"}},
        {"/DNS irc.example.net", DnsCommand{"irc.example.net"}},
        {"/kick bob", KickCommand{std::nullopt, "bob", std::nullopt}},
        {"/kick bob flooding", KickCommand{std::nullopt, "bob", "flooding"}},
        {"/kick #jak bob spammer", KickCommand{"#jak", "bob", "spammer"}},
        {"/ban bob", BanCommand{std::nullopt, "bob"}},
        {"/ban #jak *!*@evil.host", BanCommand{"#jak", "*!*@evil.host"}},
        {"/kb bob", KickBanCommand{std::nullopt, "bob", std::nullopt}},
        {"/kb bob spam", KickBanCommand{std::nullopt, "bob", "spam"}},
        {"/kb #jak bob bye now", KickBanCommand{"#jak", "bob", "bye now"}},
        {"/voice bob", VoiceCommand{std::nullopt, "bob"}},
        {"/voice #jak bob", VoiceCommand{"#jak", "bob"}},
        {"/devoice bob", DevoiceCommand{std::nullopt, "bob"}},
        {"/devoice #jak bob", DevoiceCommand{"#jak", "bob"}},
        {"/nick alice2", NickCommand{"alice2"}},
    };

    for (const auto &testCase : validCases) {
        INFO(testCase.input);
        const auto parsed = parseUserCommand(testCase.input);
        REQUIRE(parsed.has_value());
        REQUIRE(*parsed == testCase.expected);
    }

    const std::vector<std::string> invalidCases = {
        "/server",
        "/server   ",
        "/server irc.example.net 0",
        "/server irc.example.net 99999",
        "/server irc.example.net abc",
        "/server :6667",
        "/dns",
        "/dns   ",
        "/kick",
        "/kick #jak",
        "/ban",
        "/ban #jak",
        "/kb",
        "/kb #jak",
        "/voice",
        "/voice #jak",
        "/devoice",
        "/devoice #jak",
    };
    for (const auto &input : invalidCases) {
        INFO(input);
        const auto parsed = parseUserCommand(input);
        REQUIRE_FALSE(parsed.has_value());
        REQUIRE(parsed.error() == InputError::MissingArgument);
    }
}

TEST_CASE("Session executes BitchX commands and formats away, list, and userhost numerics",
          "[bitchx-commands][core]") {
    REQUIRE(isHostnameOrAddress(/*target=*/"irc.example.net"));
    REQUIRE(isHostnameOrAddress(/*target=*/"2001:db8::1"));
    REQUIRE_FALSE(isHostnameOrAddress(/*target=*/"bob"));

    REQUIRE(extractUserhostHost(/*reply=*/"bob=+~b@bob.example.net", /*nick=*/"bob") ==
            "bob.example.net");
    REQUIRE(extractUserhostHost(/*reply=*/"bob*=-user@irc.host.org carol=+c@other",
                                /*nick=*/"BOB") == "irc.host.org");
    REQUIRE_FALSE(extractUserhostHost(/*reply=*/"carol=+c@other", /*nick=*/"bob").has_value());

    Session session = makeJoinedSession();
    REQUIRE_FALSE(session.isAway());

    const auto awaySet = session.executeInput(/*input=*/"/away Grabbing coffee");
    REQUIRE(awaySet.has_value());
    REQUIRE(awaySet->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "AWAY", {"Grabbing coffee"}}});

    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "306",
                                    {"alice", "You have been marked as being away"}});
    REQUIRE(session.isAway());

    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "301",
                                    {"alice", "bob", "Out to lunch"}});

    const auto backCmd = session.executeInput(/*input=*/"/back");
    REQUIRE(backCmd.has_value());
    REQUIRE(backCmd->outbound == std::vector<Message>{Message{{}, std::nullopt, "AWAY", {}}});

    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "305",
                                    {"alice", "You are no longer marked as being away"}});
    REQUIRE_FALSE(session.isAway());

    const auto listAll = session.executeInput(/*input=*/"/list");
    REQUIRE(listAll.has_value());
    REQUIRE(listAll->outbound == std::vector<Message>{Message{{}, std::nullopt, "LIST", {}}});

    const auto listFiltered = session.executeInput(/*input=*/"/list #cpp");
    REQUIRE(listFiltered.has_value());
    REQUIRE(listFiltered->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "LIST", {"#cpp"}}});

    (void)session.onMessage(Message{
        {}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "321", {"alice", "Channel", "Users"}});
    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "322",
                                    {"alice", "#jak", "42", "BitchX vibes"}});
    (void)session.onMessage(Message{
        {}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "323", {"alice", "End of /LIST"}});

    const auto kickCmd = session.executeInput(/*input=*/"/kick bob stop flooding");
    REQUIRE(kickCmd.has_value());
    REQUIRE(kickCmd->outbound == std::vector<Message>{Message{
                                     {}, std::nullopt, "KICK", {"#jak", "bob", "stop flooding"}}});

    const auto banNick = session.executeInput(/*input=*/"/ban bob");
    REQUIRE(banNick.has_value());
    REQUIRE(banNick->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "MODE", {"#jak", "+b", "bob!*@*"}}});

    const auto banMask = session.executeInput(/*input=*/"/ban *!*@bad.host");
    REQUIRE(banMask.has_value());
    REQUIRE(banMask->outbound == std::vector<Message>{Message{
                                     {}, std::nullopt, "MODE", {"#jak", "+b", "*!*@bad.host"}}});

    const auto kbCmd = session.executeInput(/*input=*/"/kb bob spam");
    REQUIRE(kbCmd.has_value());
    REQUIRE(kbCmd->outbound == std::vector<Message>{
                                   Message{{}, std::nullopt, "MODE", {"#jak", "+b", "bob!*@*"}},
                                   Message{{}, std::nullopt, "KICK", {"#jak", "bob", "spam"}},
                               });

    const auto voiceCmd = session.executeInput(/*input=*/"/voice bob");
    REQUIRE(voiceCmd.has_value());
    REQUIRE(voiceCmd->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "MODE", {"#jak", "+v", "bob"}}});

    const auto devoiceCmd = session.executeInput(/*input=*/"/devoice bob");
    REQUIRE(devoiceCmd.has_value());
    REQUIRE(devoiceCmd->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "MODE", {"#jak", "-v", "bob"}}});

    const auto dnsNick = session.executeInput(/*input=*/"/dns bob");
    REQUIRE(dnsNick.has_value());
    REQUIRE(dnsNick->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "USERHOST", {"bob"}}});

    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "302",
                                    {"alice", "bob=+~b@bob.example.net"}});
    REQUIRE(session.takeDnsLookup() == DnsLookupRequest{"bob", "bob.example.net"});
    REQUIRE_FALSE(session.takeDnsLookup().has_value());

    const auto disconnectCmd = session.executeInput(/*input=*/"/disconnect later");
    REQUIRE(disconnectCmd.has_value());
    REQUIRE(disconnectCmd->quitRequested);
    REQUIRE(disconnectCmd->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "QUIT", {"later"}}});

    const auto channelLines = session.buffer(/*target=*/"#jak")->formattedLines();
    REQUIRE(containsSubstring(channelLines, /*needle=*/"marked as being away"));
    REQUIRE(containsSubstring(channelLines, /*needle=*/"[AWAY] bob: Out to lunch"));
    REQUIRE(containsSubstring(channelLines, /*needle=*/"no longer marked as being away"));
    REQUIRE(containsSubstring(channelLines, /*needle=*/"LIST #jak (42): BitchX vibes"));
    REQUIRE(containsSubstring(channelLines, /*needle=*/"End of /LIST"));
}

TEST_CASE("IrcClient switches servers via /server, disconnects via /disconnect, and resolves /dns",
          "[bitchx-commands]") {
    std::vector<ScriptStep> script1 = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":first.irc 001 alice :Welcome to first"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@h JOIN #jak"},
        ExpectCommand{"AWAY"},
        SendLine{":first.irc 306 alice :You have been marked as being away"},
        ExpectCommand{"AWAY"},
        SendLine{":first.irc 305 alice :You are no longer marked as being away"},
        ExpectCommand{"LIST"},
        SendLine{":first.irc 321 alice Channel :Users Name"},
        SendLine{":first.irc 322 alice #jak 12 :Welcome topic"},
        SendLine{":first.irc 323 alice :End of /LIST"},
        ExpectCommand{"USERHOST"},
        SendLine{":first.irc 302 alice :bob=+~b@bob.example.net"},
        ExpectCommand{"MODE"},
        ExpectCommand{"MODE"},
        ExpectCommand{"MODE"},
        ExpectCommand{"KICK"},
    };
    FakeIrcServer server1(std::move(script1));

    std::vector<ScriptStep> script2 = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":second.irc 001 alice :Welcome to second"},
        ExpectCommand{"QUIT"},
    };
    FakeIrcServer server2(std::move(script2));

    IrcClient client;
    client.setDnsResolver([](std::string_view host) -> std::vector<std::string> {
        if (host == "example.org") {
            return {"93.184.216.34"};
        }
        if (host == "bob.example.net") {
            return {"198.51.100.7"};
        }
        return {};
    });

    ConnectConfig config;
    config.host = server1.host();
    config.port = server1.port();
    config.identity = defaultIdentity();
    config.autoJoin = {"#jak"};

    REQUIRE(client.connect(config).has_value());
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));

    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/away brb", 0}));
    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/back", 0}));
    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/list", 0}));
    REQUIRE_FALSE(
        dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/dns example.org", 0}));
    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/dns bob", 0}));
    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/voice bob", 0}));
    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/devoice bob", 0}));
    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/kb bob bye", 0}));

    REQUIRE(server1.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/8, /*timeout=*/2000ms));

    const auto lines = client.bufferLines(/*target=*/"#jak");
    REQUIRE(containsSubstring(lines, /*needle=*/"LIST #jak (12): Welcome topic"));
    REQUIRE(containsSubstring(lines, /*needle=*/"DNS example.org: 93.184.216.34"));
    REQUIRE(containsSubstring(lines, /*needle=*/"DNS bob (bob.example.net): 198.51.100.7"));

    const std::string switchCmd =
        "/server " + server2.host() + " " + std::to_string(server2.port());
    REQUIRE_FALSE(dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, switchCmd, 0}));
    REQUIRE(client.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(client.viewState(/*clockText=*/"12:00").serverName == "second.irc");

    REQUIRE_FALSE(
        dispatchUiAction(client, UiAction{UiActionKind::SubmitInput, "/disconnect bye now", 0}));
    REQUIRE(server2.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForState(ConnectionState::Disconnected, /*timeout=*/2000ms));
}
