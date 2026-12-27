#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/buffer.hpp>
#include <irc/core/channel.hpp>
#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::IrcClient;
using irc::core::BufferEntry;
using irc::core::Channel;
using irc::core::ChannelMember;
using irc::core::ConnectionState;
using irc::core::EntryKind;
using irc::core::formatMember;
using irc::core::Identity;
using irc::core::InputError;
using irc::core::ModeCommand;
using irc::core::NamesCommand;
using irc::core::NickCommand;
using irc::core::parseUserCommand;
using irc::core::Session;
using irc::core::TopicCommand;
using irc::core::UserCommand;
using irc::proto::Message;
using irc::proto::Prefix;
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
    (void)session.onMessage(Message{
        {},
        Prefix{"fake.irc", std::nullopt, std::nullopt},
        "001",
        {"alice", "Welcome to FakeIRC"},
    });
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "JOIN", {"#jak"}});
    return session;
}

std::vector<std::string> splitLines(std::string_view frame) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = frame.find('\n', start);
        if (pos == std::string_view::npos) {
            lines.emplace_back(frame.substr(start));
            break;
        }
        lines.emplace_back(frame.substr(start, pos - start));
        start = pos + 1;
    }
    return lines;
}

}

TEST_CASE("Channel sorts members, tracks topic, and applies mode changes", "[nicklist][core]") {
    Channel channel(/*name=*/"#jak");
    channel.applyNames(/*namesList=*/"carol +bob @alice @Zed +dave", /*resetExisting=*/true);

    REQUIRE(channel.formattedNicks() == std::vector<std::string>{
                                            "@alice",
                                            "@Zed",
                                            "+bob",
                                            "+dave",
                                            "carol",
                                        });
    REQUIRE(formatMember(ChannelMember{"opvoice", true, true}) == "@opvoice");
    REQUIRE(formatMember(ChannelMember{"voiced", false, true}) == "+voiced");
    REQUIRE(formatMember(ChannelMember{"plain", false, false}) == "plain");

    channel.applyModeChanges(/*modeSpec=*/"+nt-m+o", {"carol"});
    REQUIRE(channel.snapshot().modes == "+nt");
    REQUIRE(channel.formattedNicks() == std::vector<std::string>{
                                            "@alice",
                                            "@carol",
                                            "@Zed",
                                            "+bob",
                                            "+dave",
                                        });

    channel.applyModeChanges(/*modeSpec=*/"+kl+o", {"secret", "50", "bob"});
    REQUIRE(channel.snapshot().modes == "+klnt");
    REQUIRE(channel.formattedNicks()[1] == "@bob");

    channel.applyModeChanges(/*modeSpec=*/"-o-kl", {"bob", "secret"});
    REQUIRE(channel.snapshot().modes == "+nt");
    REQUIRE(channel.formattedNicks() == std::vector<std::string>{
                                            "@alice",
                                            "@carol",
                                            "@Zed",
                                            "+bob",
                                            "+dave",
                                        });

    REQUIRE(channel.renameMember(/*oldNick=*/"carol", /*newNick=*/"carrie"));
    REQUIRE(channel.removeMember(/*nick=*/"dave"));
    REQUIRE_FALSE(channel.removeMember(/*nick=*/"nobody"));
    channel.addMember(/*nick=*/"eve");
    channel.setTopic(/*topic=*/"BitchX vibes");

    const auto state = channel.snapshot();
    REQUIRE(state.name == "#jak");
    REQUIRE(state.topic == "BitchX vibes");
    REQUIRE(channel.formattedNicks() == std::vector<std::string>{
                                            "@alice",
                                            "@carrie",
                                            "@Zed",
                                            "+bob",
                                            "eve",
                                        });
}

TEST_CASE("parseUserCommand parses /topic, /mode, /nick, and /names", "[nicklist][core]") {
    struct SuccessCase {
        std::string input;
        UserCommand expected;
    };

    const std::vector<SuccessCase> validCases = {
        {"/topic", TopicCommand{std::nullopt}},
        {"/TOPIC New channel topic", TopicCommand{"New channel topic"}},
        {"/mode +nt", ModeCommand{std::nullopt, "+nt", {}}},
        {"/mode +o bob", ModeCommand{std::nullopt, "+o", {"bob"}}},
        {"/MODE #jak +ov alice bob", ModeCommand{"#jak", "+ov", {"alice", "bob"}}},
        {"/nick alice2", NickCommand{"alice2"}},
        {"/names", NamesCommand{std::nullopt}},
        {"/names #jak", NamesCommand{"#jak"}},
    };

    for (const auto &testCase : validCases) {
        INFO(testCase.input);
        const auto parsed = parseUserCommand(testCase.input);
        REQUIRE(parsed.has_value());
        REQUIRE(*parsed == testCase.expected);
    }

    const std::vector<std::string> missingArgCases = {
        "/mode", "/mode   ", "/mode #jak", "/nick", "/nick   ",
    };
    for (const auto &input : missingArgCases) {
        INFO(input);
        const auto parsed = parseUserCommand(input);
        REQUIRE_FALSE(parsed.has_value());
        REQUIRE(parsed.error() == InputError::MissingArgument);
    }
}

TEST_CASE("Session handles 353/366, 332/331, TOPIC, MODE, 324, NICK, QUIT, KICK, and commands",
          "[nicklist][core]") {
    Session session = makeJoinedSession();

    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "353",
                                    {"alice", "=", "#jak", "@alice +bob"}});
    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "353",
                                    {"alice", "=", "#jak", "carol"}});
    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "366",
                                    {"alice", "#jak", "End of /NAMES"}});

    auto state = session.channelState(/*channel=*/"#jak");
    REQUIRE(state.has_value());
    REQUIRE(state->members.size() == 3);
    REQUIRE(formatMember(state->members[0]) == "@alice");
    REQUIRE(formatMember(state->members[1]) == "+bob");
    REQUIRE(formatMember(state->members[2]) == "carol");

    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "332",
                                    {"alice", "#jak", "Initial topic"}});
    REQUIRE(session.channelState(/*channel=*/"#jak")->topic == "Initial topic");

    (void)session.onMessage(Message{{}, Prefix{"bob", "~b", "h"}, "TOPIC", {"#jak", "Updated"}});
    REQUIRE(session.channelState(/*channel=*/"#jak")->topic == "Updated");

    (void)session.onMessage(Message{
        {}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "331", {"alice", "#jak", "No topic"}});
    REQUIRE(session.channelState(/*channel=*/"#jak")->topic.empty());

    (void)session.onMessage(Message{
        {}, Prefix{"fake.irc", std::nullopt, std::nullopt}, "324", {"alice", "#jak", "+nt"}});
    REQUIRE(session.channelState(/*channel=*/"#jak")->modes == "+nt");

    (void)session.onMessage(
        Message{{}, Prefix{"alice", "~a", "h"}, "MODE", {"#jak", "+o", "carol"}});
    state = session.channelState(/*channel=*/"#jak");
    REQUIRE(formatMember(state->members[0]) == "@alice");
    REQUIRE(formatMember(state->members[1]) == "@carol");
    REQUIRE(formatMember(state->members[2]) == "+bob");

    (void)session.onMessage(Message{{}, Prefix{"bob", "~b", "h"}, "NICK", {"bobby"}});
    (void)session.onMessage(Message{{}, Prefix{"alice", "~a", "h"}, "NICK", {"alice2"}});
    REQUIRE(session.identity().nick == "alice2");
    state = session.channelState(/*channel=*/"#jak");
    REQUIRE(formatMember(state->members[0]) == "@alice2");
    REQUIRE(formatMember(state->members[1]) == "@carol");
    REQUIRE(formatMember(state->members[2]) == "+bobby");

    (void)session.onMessage(Message{{}, Prefix{"carol", "~c", "h"}, "QUIT", {"Ping timeout"}});
    state = session.channelState(/*channel=*/"#jak");
    REQUIRE(state->members.size() == 2);

    (void)session.onMessage(
        Message{{}, Prefix{"alice2", "~a", "h"}, "KICK", {"#jak", "bobby", "bye"}});
    state = session.channelState(/*channel=*/"#jak");
    REQUIRE(state->members.size() == 1);
    REQUIRE(formatMember(state->members[0]) == "@alice2");

    const auto topicQuery = session.executeInput(/*input=*/"/topic");
    REQUIRE(topicQuery.has_value());
    REQUIRE(topicQuery->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "TOPIC", {"#jak"}}});

    const auto topicSet = session.executeInput(/*input=*/"/topic Hello world");
    REQUIRE(topicSet.has_value());
    REQUIRE(topicSet->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "TOPIC", {"#jak", "Hello world"}}});

    const auto modeSet = session.executeInput(/*input=*/"/mode +m");
    REQUIRE(modeSet.has_value());
    REQUIRE(modeSet->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "MODE", {"#jak", "+m"}}});

    const auto nickSet = session.executeInput(/*input=*/"/nick alice3");
    REQUIRE(nickSet.has_value());
    REQUIRE(nickSet->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "NICK", {"alice3"}}});

    const auto namesReq = session.executeInput(/*input=*/"/names");
    REQUIRE(namesReq.has_value());
    REQUIRE(namesReq->outbound ==
            std::vector<Message>{Message{{}, std::nullopt, "NAMES", {"#jak"}}});

    (void)session.onMessage(
        Message{{}, Prefix{"op", "~o", "h"}, "KICK", {"#jak", "alice2", "out"}});
    REQUIRE_FALSE(session.isJoined(/*channel=*/"#jak"));
    REQUIRE(session.activeWindow().target == "status");
}

TEST_CASE("TUI renders topic bar, status modes, and responsive nicklist sidebar",
          "[nicklist][tui]") {
    ViewState state;
    state.clockText = "17:20";
    state.nick = "alice";
    state.windowNumber = 2;
    state.activeTarget = "#jak";
    state.serverName = "fake.irc";
    state.connectionState = ConnectionState::Registered;
    state.topic = "BitchX vibes";
    state.channelModes = "+nt";
    state.nicks = {"@alice", "+bob", "carol"};
    state.entries = {
        BufferEntry{EntryKind::Join, "alice", "#jak"},
        BufferEntry{EntryKind::Message, "bob", "hello"},
    };
    state.inputText = "hi";

    const auto wideLines = splitLines(renderToString(state, ViewportSize{80, 8}));
    REQUIRE(wideLines.size() == 8);
    for (const auto &line : wideLines) {
        REQUIRE(line.size() == 80);
    }
    REQUIRE(wideLines[0].starts_with("#jak: BitchX vibes"));
    REQUIRE(wideLines[1].find("| @alice") != std::string::npos);
    REQUIRE(wideLines[2].find("| +bob") != std::string::npos);
    REQUIRE(wideLines[3].find("| carol") != std::string::npos);
    REQUIRE(wideLines[5].starts_with("<bob> hello"));
    REQUIRE(wideLines[6].starts_with("[17:20] [alice] [2:#jak(+nt)] [fake.irc] [registered]"));
    REQUIRE(wideLines[7].starts_with("[#jak] hi"));

    const auto narrowLines = splitLines(renderToString(state, ViewportSize{30, 8}));
    REQUIRE(narrowLines.size() == 8);
    for (const auto &line : narrowLines) {
        REQUIRE(line.size() == 30);
    }
    REQUIRE(narrowLines[0].starts_with("#jak: BitchX vibes"));
    REQUIRE(narrowLines[1].find("| @alice") == std::string::npos);
    REQUIRE(narrowLines[5].starts_with("<bob> hello"));
}

TEST_CASE("IrcClient tracks nicklist, topic, and modes end to end against FakeIrcServer",
          "[nicklist]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome"},
        ExpectCommand{"JOIN"},
        SendLine{":alice!~a@host JOIN #jak"},
        SendLine{":fake.irc 332 alice #jak :Hack the planet"},
        SendLine{":fake.irc 353 alice = #jak :@alice +bob carol"},
        SendLine{":fake.irc 366 alice #jak :End of /NAMES list"},
        SendLine{":fake.irc 324 alice #jak +nt"},
        SendLine{":alice!~a@host MODE #jak +o bob"},
        ExpectCommand{"TOPIC"},
        SendLine{":alice!~a@host TOPIC #jak :New topic"},
        ExpectCommand{"MODE"},
        SendLine{":alice!~a@host MODE #jak +m"},
        ExpectCommand{"NAMES"},
        ExpectCommand{"NICK"},
        SendLine{":alice!~a@host NICK :alice2"},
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
    REQUIRE(client.waitForJoined(/*channel=*/"#jak", /*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/3, /*timeout=*/2000ms));

    REQUIRE(client.executeInput(/*input=*/"/topic New topic").has_value());
    REQUIRE(client.executeInput(/*input=*/"/mode +m").has_value());
    REQUIRE(client.executeInput(/*input=*/"/names").has_value());
    REQUIRE(client.executeInput(/*input=*/"/nick alice2").has_value());

    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(client.waitForBufferCount(/*target=*/"#jak", /*count=*/6, /*timeout=*/2000ms));

    const auto channel = client.channelState(/*channel=*/"#jak");
    REQUIRE(channel.has_value());
    REQUIRE(channel->topic == "New topic");
    REQUIRE(channel->modes == "+mnt");
    REQUIRE(channel->members.size() == 3);
    REQUIRE(formatMember(channel->members[0]) == "@alice2");
    REQUIRE(formatMember(channel->members[1]) == "@bob");
    REQUIRE(formatMember(channel->members[2]) == "carol");

    const auto frame = renderToString(client.viewState(/*clockText=*/"18:10", /*inputText=*/""),
                                      ViewportSize{80, 8});
    REQUIRE(frame.find("#jak: New topic") != std::string::npos);
    REQUIRE(frame.find("[18:10] [alice2] [2:#jak(+mnt)] [fake.irc] [registered]") !=
            std::string::npos);
    REQUIRE(frame.find("| @alice2") != std::string::npos);
    REQUIRE(frame.find("| @bob") != std::string::npos);
}
