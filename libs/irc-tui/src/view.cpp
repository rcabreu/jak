#include <irc/tui/view.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include <ftxui/dom/elements.hpp>
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/color.hpp>
#include <ftxui/screen/screen.hpp>

namespace irc::tui {
namespace {

using irc::core::BufferEntry;
using irc::core::ConnectionState;
using irc::core::EntryKind;

constexpr int nicklistMinWidth = 40;
constexpr int nicklistWidth = 16;

std::string_view fallback(std::string_view value, std::string_view defaultValue) {
    return value.empty() ? defaultValue : value;
}

std::string_view connectionStateLabel(ConnectionState state) {
    switch (state) {
    case ConnectionState::Disconnected:
        return "disconnected";
    case ConnectionState::Connecting:
        return "connecting";
    case ConnectionState::Registering:
        return "registering";
    case ConnectionState::Registered:
        return "registered";
    }
    return "disconnected";
}

ftxui::Color toFtxuiColor(ThemeColor color) {
    static const std::array<std::pair<ThemeColor, ftxui::Color>, 16> palette{{
        {ThemeColor::Black, ftxui::Color::Black},
        {ThemeColor::Red, ftxui::Color::Red},
        {ThemeColor::Green, ftxui::Color::Green},
        {ThemeColor::Yellow, ftxui::Color::Yellow},
        {ThemeColor::Blue, ftxui::Color::Blue},
        {ThemeColor::Magenta, ftxui::Color::Magenta},
        {ThemeColor::Cyan, ftxui::Color::Cyan},
        {ThemeColor::GrayLight, ftxui::Color::GrayLight},
        {ThemeColor::GrayDark, ftxui::Color::GrayDark},
        {ThemeColor::RedLight, ftxui::Color::RedLight},
        {ThemeColor::GreenLight, ftxui::Color::GreenLight},
        {ThemeColor::YellowLight, ftxui::Color::YellowLight},
        {ThemeColor::BlueLight, ftxui::Color::BlueLight},
        {ThemeColor::MagentaLight, ftxui::Color::MagentaLight},
        {ThemeColor::CyanLight, ftxui::Color::CyanLight},
        {ThemeColor::White, ftxui::Color::White},
    }};
    for (const auto &[key, mapped] : palette) {
        if (key == color) {
            return mapped;
        }
    }
    return ftxui::Color::White;
}

std::size_t clampedScrollOffset(std::size_t entryCount, int paneHeight, std::size_t scrollOffset) {
    if (paneHeight <= 0) {
        return 0;
    }
    const auto visibleCount = static_cast<std::size_t>(paneHeight);
    const std::size_t shownCount = std::min(entryCount, visibleCount);
    const std::size_t maxScroll = entryCount - shownCount;
    return std::min(scrollOffset, maxScroll);
}

ftxui::Element singleLine(ftxui::Element element) {
    return std::move(element) | ftxui::xframe |
           ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, /*value=*/1);
}

ftxui::Color toFtxuiTextColor(irc::core::TextColor color, const Theme &theme) {
    static const std::array<std::pair<irc::core::TextColor, ftxui::Color>, 16> palette{{
        {irc::core::TextColor::Black, ftxui::Color::Black},
        {irc::core::TextColor::Red, ftxui::Color::Red},
        {irc::core::TextColor::Green, ftxui::Color::Green},
        {irc::core::TextColor::Yellow, ftxui::Color::Yellow},
        {irc::core::TextColor::Blue, ftxui::Color::Blue},
        {irc::core::TextColor::Magenta, ftxui::Color::Magenta},
        {irc::core::TextColor::Cyan, ftxui::Color::Cyan},
        {irc::core::TextColor::GrayLight, ftxui::Color::GrayLight},
        {irc::core::TextColor::GrayDark, ftxui::Color::GrayDark},
        {irc::core::TextColor::RedLight, ftxui::Color::RedLight},
        {irc::core::TextColor::GreenLight, ftxui::Color::GreenLight},
        {irc::core::TextColor::YellowLight, ftxui::Color::YellowLight},
        {irc::core::TextColor::BlueLight, ftxui::Color::BlueLight},
        {irc::core::TextColor::MagentaLight, ftxui::Color::MagentaLight},
        {irc::core::TextColor::CyanLight, ftxui::Color::CyanLight},
        {irc::core::TextColor::White, ftxui::Color::White},
    }};
    for (const auto &[key, mapped] : palette) {
        if (key == color) {
            return mapped;
        }
    }
    return toFtxuiColor(theme.accent);
}

ftxui::Element renderBannerRow(const BufferEntry &entry, const Theme &theme) {
    if (entry.spans.empty()) {
        return singleLine(ftxui::hbox({
            ftxui::text(entry.text) | ftxui::bold | ftxui::color(toFtxuiColor(theme.accent)),
            ftxui::filler(),
        }));
    }
    ftxui::Elements parts;
    parts.reserve(entry.spans.size() + 1);
    for (const auto &span : entry.spans) {
        ftxui::Element piece =
            ftxui::text(span.text) | ftxui::color(toFtxuiTextColor(span.foreground, theme));
        if (span.bold) {
            piece = std::move(piece) | ftxui::bold;
        }
        parts.push_back(std::move(piece));
    }
    parts.push_back(ftxui::filler());
    return singleLine(ftxui::hbox(std::move(parts)));
}

ftxui::Element renderEntryRow(const BufferEntry &entry, const Theme &theme) {
    const ftxui::Color accent = toFtxuiColor(theme.accent);
    const ftxui::Color text = toFtxuiColor(theme.text);
    const ftxui::Color systemText = toFtxuiColor(theme.systemText);
    const ftxui::Color sender = toFtxuiColor(theme.sender);

    switch (entry.kind) {
    case EntryKind::Message:
        return singleLine(ftxui::hbox({
            ftxui::text("<") | ftxui::color(accent),
            ftxui::text(entry.sender) | ftxui::bold | ftxui::color(sender),
            ftxui::text(">") | ftxui::color(accent),
            ftxui::text(" "),
            ftxui::text(entry.text) | ftxui::color(text),
            ftxui::filler(),
        }));
    case EntryKind::Action:
        return singleLine(ftxui::hbox({
            ftxui::text("*") | ftxui::bold | ftxui::color(accent),
            ftxui::text(" "),
            ftxui::text(entry.sender) | ftxui::bold | ftxui::color(sender),
            ftxui::text(" "),
            ftxui::text(entry.text) | ftxui::color(text),
            ftxui::filler(),
        }));
    case EntryKind::Join:
        return singleLine(ftxui::hbox({
            ftxui::text("***") | ftxui::color(accent),
            ftxui::text(" "),
            ftxui::text(entry.sender) | ftxui::bold | ftxui::color(accent),
            ftxui::text(" has joined ") | ftxui::color(systemText),
            ftxui::text(entry.text) | ftxui::bold | ftxui::color(text),
            ftxui::filler(),
        }));
    case EntryKind::System:
        return singleLine(ftxui::hbox({
            ftxui::text("***") | ftxui::color(accent),
            ftxui::text(" "),
            ftxui::text(entry.text) | ftxui::color(systemText),
            ftxui::filler(),
        }));
    case EntryKind::Banner:
        return renderBannerRow(entry, theme);
    }
    return singleLine(ftxui::text(""));
}

ftxui::Element renderMessagePane(const std::vector<BufferEntry> &entries, int paneHeight,
                                 std::size_t clampedScroll, const Theme &theme) {
    const auto visibleCount = static_cast<std::size_t>(paneHeight);
    const std::size_t shownCount = std::min(entries.size(), visibleCount);
    const std::size_t blankCount = visibleCount - shownCount;
    const std::size_t endIndex = entries.size() - clampedScroll;
    const std::size_t startIndex = endIndex - shownCount;

    ftxui::Elements rows;
    rows.reserve(visibleCount);
    for (std::size_t i = 0; i < blankCount; ++i) {
        rows.push_back(singleLine(ftxui::text("")));
    }
    for (std::size_t i = startIndex; i < endIndex; ++i) {
        rows.push_back(renderEntryRow(entries[i], theme));
    }
    return ftxui::vbox(std::move(rows)) | ftxui::bgcolor(toFtxuiColor(theme.background));
}

ftxui::Element renderTopicBar(const ViewState &state) {
    const std::string_view target = fallback(state.activeTarget, /*defaultValue=*/"status");
    return singleLine(ftxui::hbox({
               ftxui::text(std::string(target) + ":") | ftxui::bold |
                   ftxui::color(toFtxuiColor(state.theme.accent)),
               ftxui::text(" "),
               ftxui::text(state.topic) | ftxui::color(toFtxuiColor(state.theme.barText)),
               ftxui::filler(),
           })) |
           ftxui::bgcolor(toFtxuiColor(state.theme.barBackground));
}

std::size_t clampedNicklistOffset(std::size_t nickCount, int paneHeight,
                                  std::size_t nicklistOffset) {
    if (paneHeight <= 0) {
        return 0;
    }
    const auto visibleCount = static_cast<std::size_t>(paneHeight);
    if (nickCount <= visibleCount) {
        return 0;
    }
    const std::size_t maxOffset = nickCount - visibleCount;
    return std::min(nicklistOffset, maxOffset);
}

char nickScrollIndicator(std::size_t row, std::size_t visibleCount, bool hasAbove, bool hasBelow) {
    if (row == 0 && hasAbove) {
        return '^';
    }
    if (row + 1 == visibleCount && hasBelow) {
        return 'v';
    }
    return '\0';
}

ftxui::Element renderNickRow(const std::vector<std::string> &nicks, std::size_t index,
                             char scrollIndicator, const Theme &theme) {
    const ftxui::Color accent = toFtxuiColor(theme.accent);
    if (index >= nicks.size()) {
        return singleLine(ftxui::hbox({
            ftxui::text("|") | ftxui::color(accent),
            ftxui::filler(),
        }));
    }
    ftxui::Elements parts{
        ftxui::text("|") | ftxui::color(accent),
        ftxui::text(" "),
        ftxui::text(nicks[index]) | ftxui::color(toFtxuiColor(theme.text)) | ftxui::xframe |
            ftxui::flex,
    };
    if (scrollIndicator != '\0') {
        parts.push_back(ftxui::text(std::string(/*count=*/1, scrollIndicator)) | ftxui::bold |
                        ftxui::color(accent));
    }
    return ftxui::hbox(std::move(parts)) | ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, /*value=*/1);
}

ftxui::Element renderNicklistPane(const std::vector<std::string> &nicks, int paneHeight,
                                  std::size_t nicklistOffset, const Theme &theme) {
    const auto visibleCount = static_cast<std::size_t>(paneHeight);
    const std::size_t offset = clampedNicklistOffset(nicks.size(), paneHeight, nicklistOffset);
    const bool hasAbove = offset > 0;
    const bool hasBelow = offset + visibleCount < nicks.size();
    ftxui::Elements rows;
    rows.reserve(visibleCount);
    for (std::size_t i = 0; i < visibleCount; ++i) {
        const char indicator = nickScrollIndicator(i, visibleCount, hasAbove, hasBelow);
        rows.push_back(renderNickRow(nicks, offset + i, indicator, theme));
    }
    return ftxui::vbox(std::move(rows)) | ftxui::bgcolor(toFtxuiColor(theme.background)) |
           ftxui::size(ftxui::WIDTH, ftxui::EQUAL, nicklistWidth);
}

ftxui::Element renderMessageArea(const ViewState &state, int viewportWidth, int paneHeight,
                                 std::size_t clampedScroll) {
    if (state.nicks.empty() || viewportWidth < nicklistMinWidth) {
        return renderMessagePane(state.entries, paneHeight, clampedScroll, state.theme);
    }
    const int messageWidth = viewportWidth - nicklistWidth;
    return ftxui::hbox({
        renderMessagePane(state.entries, paneHeight, clampedScroll, state.theme) |
            ftxui::size(ftxui::WIDTH, ftxui::EQUAL, messageWidth),
        renderNicklistPane(state.nicks, paneHeight, state.nicklistOffset, state.theme),
    });
}

std::string formatWindowTarget(std::size_t windowNumber, std::string_view target,
                               std::string_view channelModes) {
    std::string value = std::to_string(windowNumber) + ":" + std::string(target);
    if (!channelModes.empty()) {
        value += "(" + std::string(channelModes) + ")";
    }
    return value;
}

ftxui::Element renderStatusSegment(std::string_view value, const Theme &theme) {
    const ftxui::Color barAccent = toFtxuiColor(theme.barAccent);
    const ftxui::Color barText = toFtxuiColor(theme.barText);
    return ftxui::hbox({
        ftxui::text("[") | ftxui::color(barAccent),
        ftxui::text(value) | ftxui::bold | ftxui::color(barText),
        ftxui::text("]") | ftxui::color(barAccent),
    });
}

ftxui::Element renderConnectionSegment(ConnectionState state, const Theme &theme) {
    const std::string_view label = connectionStateLabel(state);
    if (state == ConnectionState::Disconnected) {
        return ftxui::text("[" + std::string(label) + "]") | ftxui::bold |
               ftxui::color(ftxui::Color::White) | ftxui::bgcolor(ftxui::Color::Red);
    }
    return renderStatusSegment(label, theme);
}

ftxui::Element renderMentionBadge(std::string_view channel) {
    return ftxui::text("[PING " + std::string(channel) + "]") | ftxui::bold |
           ftxui::color(ftxui::Color::Black) | ftxui::bgcolor(ftxui::Color::DarkOrange);
}

ftxui::Element renderStatusBar(const ViewState &state, std::size_t clampedScroll) {
    const std::string_view clock = fallback(state.clockText, /*defaultValue=*/"--:--");
    const std::string_view nick = fallback(state.nick, /*defaultValue=*/"none");
    const std::string_view target = fallback(state.activeTarget, /*defaultValue=*/"status");
    const std::string_view server = fallback(state.serverName, /*defaultValue=*/"offline");
    const std::string clockSegment = "[" + std::string(clock) + "]";
    const std::string windowTarget =
        formatWindowTarget(state.windowNumber, target, state.channelModes);

    ftxui::Element mainSegments = ftxui::hbox({
        ftxui::text(clockSegment) | ftxui::bold | ftxui::color(toFtxuiColor(state.theme.barAccent)),
        ftxui::text(" "),
        renderStatusSegment(nick, state.theme),
        ftxui::text(" "),
        renderStatusSegment(windowTarget, state.theme),
        ftxui::text(" "),
        renderStatusSegment(server, state.theme),
        ftxui::text(" "),
        renderConnectionSegment(state.connectionState, state.theme),
        ftxui::filler(),
    });
    if (clampedScroll == 0 && state.mentionChannel.empty()) {
        return singleLine(std::move(mainSegments)) |
               ftxui::bgcolor(toFtxuiColor(state.theme.barBackground));
    }
    ftxui::Elements barParts;
    barParts.push_back(std::move(mainSegments) | ftxui::xframe | ftxui::flex);
    if (!state.mentionChannel.empty()) {
        barParts.push_back(ftxui::text(" "));
        barParts.push_back(renderMentionBadge(state.mentionChannel));
    }
    if (clampedScroll > 0) {
        barParts.push_back(ftxui::text(" "));
        barParts.push_back(renderStatusSegment("+" + std::to_string(clampedScroll), state.theme));
    }
    return ftxui::hbox(std::move(barParts)) |
           ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, /*value=*/1) |
           ftxui::bgcolor(toFtxuiColor(state.theme.barBackground));
}

ftxui::Element renderInputBar(const ViewState &state) {
    const std::string_view target = fallback(state.activeTarget, /*defaultValue=*/"status");
    const ftxui::Color inputAccent = toFtxuiColor(state.theme.inputAccent);
    const ftxui::Color inputText = toFtxuiColor(state.theme.inputText);
    return singleLine(ftxui::hbox({
               ftxui::text("[") | ftxui::color(inputAccent),
               ftxui::text(target) | ftxui::bold | ftxui::color(inputText),
               ftxui::text("]") | ftxui::color(inputAccent),
               ftxui::text(" "),
               ftxui::text(state.inputText) | ftxui::color(inputText),
               ftxui::filler(),
           })) |
           ftxui::bgcolor(toFtxuiColor(state.theme.inputBackground));
}

ftxui::Element buildDocument(const ViewState &state, ViewportSize viewport) {
    if (viewport.height == 1) {
        return renderInputBar(state);
    }
    if (viewport.height == 2) {
        return ftxui::vbox({
            renderStatusBar(state, /*clampedScroll=*/0),
            renderInputBar(state),
        });
    }
    if (!state.topic.empty() && viewport.height >= 4) {
        const int paneHeight = viewport.height - 3;
        const std::size_t clampedScroll =
            clampedScrollOffset(state.entries.size(), paneHeight, state.scrollOffset);
        return ftxui::vbox({
            renderTopicBar(state),
            renderMessageArea(state, viewport.width, paneHeight, clampedScroll),
            renderStatusBar(state, clampedScroll),
            renderInputBar(state),
        });
    }
    const int paneHeight = viewport.height - 2;
    const std::size_t clampedScroll =
        clampedScrollOffset(state.entries.size(), paneHeight, state.scrollOffset);
    return ftxui::vbox({
        renderMessageArea(state, viewport.width, paneHeight, clampedScroll),
        renderStatusBar(state, clampedScroll),
        renderInputBar(state),
    });
}

ftxui::Screen renderScreen(const ViewState &state, ViewportSize viewport) {
    auto screen = ftxui::Screen::Create(ftxui::Dimension::Fixed(viewport.width),
                                        ftxui::Dimension::Fixed(viewport.height));
    ftxui::Render(screen, buildDocument(state, viewport));
    return screen;
}

std::string extractPlainText(const ftxui::Screen &screen) {
    const int width = screen.dimx();
    const int height = screen.dimy();
    std::string output;
    output.reserve(static_cast<std::size_t>(height) * static_cast<std::size_t>(width + 1));

    for (int row = 0; row < height; ++row) {
        if (row > 0) {
            output.push_back('\n');
        }
        for (int col = 0; col < width; ++col) {
            const std::string &cell = screen.CellAt(col, row).character;
            if (cell.empty()) {
                output.push_back(' ');
            } else {
                output.append(cell);
            }
        }
    }
    return output;
}

bool isEmptyViewport(ViewportSize viewport) { return viewport.width <= 0 || viewport.height <= 0; }

}

namespace detail {

ftxui::Element buildViewElement(const ViewState &state, ViewportSize viewport) {
    if (isEmptyViewport(viewport)) {
        return ftxui::text("");
    }
    return buildDocument(state, viewport);
}

}

std::string renderToString(const ViewState &state, ViewportSize viewport) {
    if (isEmptyViewport(viewport)) {
        return {};
    }
    return extractPlainText(renderScreen(state, viewport));
}

std::string renderToAnsi(const ViewState &state, ViewportSize viewport) {
    if (isEmptyViewport(viewport)) {
        return {};
    }
    return renderScreen(state, viewport).ToString();
}

}
