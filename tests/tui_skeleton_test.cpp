#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <irc/core/buffer.hpp>
#include <irc/core/session.hpp>
#include <irc/tui/view.hpp>

using irc::core::BufferEntry;
using irc::core::ConnectionState;
using irc::core::EntryKind;
using irc::tui::renderToAnsi;
using irc::tui::renderToString;
using irc::tui::ViewportSize;
using irc::tui::ViewState;

namespace {

std::string padLine(std::string_view text, std::size_t width) {
    if (text.size() >= width) {
        return std::string(text.substr(0, width));
    }
    std::string result(text);
    result.append(width - text.size(), ' ');
    return result;
}

std::string joinLines(const std::vector<std::string> &lines) {
    std::string result;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (index > 0) {
            result.push_back('\n');
        }
        result.append(lines[index]);
    }
    return result;
}

std::vector<std::string> splitLines(std::string_view frame) {
    std::vector<std::string> lines;
    if (frame.empty()) {
        return lines;
    }
    std::size_t start = 0;
    while (true) {
        const std::size_t newlinePos = frame.find('\n', start);
        if (newlinePos == std::string_view::npos) {
            lines.emplace_back(frame.substr(start));
            break;
        }
        lines.emplace_back(frame.substr(start, newlinePos - start));
        start = newlinePos + 1;
    }
    return lines;
}

ViewState sampleState() {
    ViewState state;
    state.clockText = "17:20";
    state.nick = "alice";
    state.windowNumber = 1;
    state.activeTarget = "#jak";
    state.serverName = "irc.libera.chat";
    state.connectionState = ConnectionState::Registered;
    state.entries = {
        BufferEntry{EntryKind::System, "irc.libera.chat", "Welcome to Libera.Chat"},
        BufferEntry{EntryKind::Join, "alice", "#jak"},
        BufferEntry{EntryKind::Message, "bob",
                    "hey alice, jak's new BitchX TUI is coming together!"},
        BufferEntry{EntryKind::Message, "carol", "classic royal blue status bar + clean prompt"},
    };
    state.inputText = "/msg bob looks great";
    return state;
}

}

TEST_CASE("renderToString matches exact 80x8 BitchX golden snapshot", "[tui][snapshot]") {
    const ViewState state = sampleState();
    const ViewportSize viewport{80, 8};

    const std::string rendered = renderToString(state, viewport);
    const std::string expected = joinLines({
        padLine(/*text=*/"", /*width=*/80),
        padLine(/*text=*/"", /*width=*/80),
        padLine(/*text=*/"*** Welcome to Libera.Chat", /*width=*/80),
        padLine(/*text=*/"*** alice has joined #jak", /*width=*/80),
        padLine(/*text=*/"<bob> hey alice, jak's new BitchX TUI is coming together!", /*width=*/80),
        padLine(/*text=*/"<carol> classic royal blue status bar + clean prompt", /*width=*/80),
        padLine(/*text=*/"[17:20] [alice] [1:#jak] [irc.libera.chat] [registered]", /*width=*/80),
        padLine(/*text=*/"[#jak] /msg bob looks great", /*width=*/80),
    });

    REQUIRE(rendered == expected);
    REQUIRE(rendered.find('\x1b') == std::string::npos);
}

TEST_CASE("renderToString tails newest entries when buffer exceeds pane height", "[tui]") {
    ViewState state;
    state.clockText = "12:00";
    state.nick = "alice";
    state.windowNumber = 2;
    state.activeTarget = "#dev";
    state.serverName = "srv";
    state.connectionState = ConnectionState::Registered;
    state.inputText = "hi";
    for (int index = 1; index <= 6; ++index) {
        state.entries.push_back(BufferEntry{
            EntryKind::Message,
            "u" + std::to_string(index),
            "msg-" + std::to_string(index),
        });
    }

    const std::string rendered = renderToString(state, ViewportSize{40, 5});
    const std::string expected = joinLines({
        padLine(/*text=*/"<u4> msg-4", /*width=*/40),
        padLine(/*text=*/"<u5> msg-5", /*width=*/40),
        padLine(/*text=*/"<u6> msg-6", /*width=*/40),
        padLine(/*text=*/"[12:00] [alice] [2:#dev] [srv] [registered]", /*width=*/40),
        padLine(/*text=*/"[#dev] hi", /*width=*/40),
    });

    REQUIRE(rendered == expected);
}

TEST_CASE("renderToString renders empty default state and all ConnectionState labels", "[tui]") {
    const ViewState emptyState;
    const std::string rendered = renderToString(emptyState, ViewportSize{60, 4});
    const std::string expected = joinLines({
        padLine(/*text=*/"", /*width=*/60),
        padLine(/*text=*/"", /*width=*/60),
        padLine(/*text=*/"[--:--] [none] [1:status] [offline] [disconnected]", /*width=*/60),
        padLine(/*text=*/"[status] ", /*width=*/60),
    });
    REQUIRE(rendered == expected);

    const std::vector<std::pair<ConnectionState, std::string>> stateLabels = {
        {ConnectionState::Disconnected, "disconnected"},
        {ConnectionState::Connecting, "connecting"},
        {ConnectionState::Registering, "registering"},
        {ConnectionState::Registered, "registered"},
    };
    for (const auto &[connState, label] : stateLabels) {
        ViewState state;
        state.clockText = "09:30";
        state.nick = "alice";
        state.activeTarget = "#jak";
        state.serverName = "srv";
        state.connectionState = connState;

        const auto lines = splitLines(renderToString(state, ViewportSize{60, 3}));
        REQUIRE(lines.size() == 3);
        REQUIRE(lines[1] ==
                padLine("[09:30] [alice] [1:#jak] [srv] [" + label + "]", /*width=*/60));
    }
}

TEST_CASE("renderToString clips long lines and handles tiny or degenerate viewports", "[tui]") {
    ViewState state = sampleState();
    state.entries.push_back(BufferEntry{
        EntryKind::Message,
        "verylongnickname",
        "this is a very long message that must clip cleanly at twenty columns",
    });

    const auto narrowLines = splitLines(renderToString(state, ViewportSize{20, 4}));
    REQUIRE(narrowLines.size() == 4);
    for (const auto &line : narrowLines) {
        REQUIRE(line.size() == 20);
    }

    const auto twoRowLines = splitLines(renderToString(state, ViewportSize{30, 2}));
    REQUIRE(twoRowLines.size() == 2);
    REQUIRE(twoRowLines[0] == padLine(/*text=*/"[17:20] [alice] [1:#jak] [irc.", /*width=*/30));
    REQUIRE(twoRowLines[1] == padLine(/*text=*/"[#jak] /msg bob looks great", /*width=*/30));

    const auto oneRowLines = splitLines(renderToString(state, ViewportSize{30, 1}));
    REQUIRE(oneRowLines.size() == 1);
    REQUIRE(oneRowLines[0].size() == 30);

    REQUIRE(renderToString(state, ViewportSize{0, 10}).empty());
    REQUIRE(renderToString(state, ViewportSize{10, 0}).empty());
    REQUIRE(renderToString(state, ViewportSize{-5, 10}).empty());
    REQUIRE(renderToAnsi(state, ViewportSize{0, 10}).empty());
    REQUIRE(renderToAnsi(state, ViewportSize{10, -1}).empty());
}

TEST_CASE("renderToAnsi emits ANSI styling escapes alongside visible content", "[tui]") {
    const ViewState state = sampleState();
    const std::string ansi = renderToAnsi(state, ViewportSize{80, 8});

    REQUIRE_FALSE(ansi.empty());
    REQUIRE(ansi.find("\x1b[") != std::string::npos);
    REQUIRE(ansi.find("Welcome to Libera.Chat") != std::string::npos);
    REQUIRE(ansi.find("[17:20]") != std::string::npos);
    REQUIRE(ansi.find("#jak") != std::string::npos);
}
