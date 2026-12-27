#include <irc/tui/view.hpp>

#include <algorithm>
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

ftxui::Element singleLine(ftxui::Element element) {
    return std::move(element) | ftxui::xframe |
           ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, /*value=*/1);
}

ftxui::Element renderEntryRow(const BufferEntry &entry) {
    switch (entry.kind) {
    case EntryKind::Message:
        return singleLine(ftxui::hbox({
            ftxui::text("<") | ftxui::color(ftxui::Color::Cyan),
            ftxui::text(entry.sender) | ftxui::bold | ftxui::color(ftxui::Color::White),
            ftxui::text(">") | ftxui::color(ftxui::Color::Cyan),
            ftxui::text(" "),
            ftxui::text(entry.text) | ftxui::color(ftxui::Color::White),
            ftxui::filler(),
        }));
    case EntryKind::Join:
        return singleLine(ftxui::hbox({
            ftxui::text("***") | ftxui::color(ftxui::Color::Cyan),
            ftxui::text(" "),
            ftxui::text(entry.sender) | ftxui::bold | ftxui::color(ftxui::Color::Cyan),
            ftxui::text(" has joined ") | ftxui::color(ftxui::Color::GrayLight),
            ftxui::text(entry.text) | ftxui::bold | ftxui::color(ftxui::Color::White),
            ftxui::filler(),
        }));
    case EntryKind::System:
        return singleLine(ftxui::hbox({
            ftxui::text("***") | ftxui::color(ftxui::Color::Cyan),
            ftxui::text(" "),
            ftxui::text(entry.text) | ftxui::color(ftxui::Color::GrayLight),
            ftxui::filler(),
        }));
    }
    return singleLine(ftxui::text(""));
}

ftxui::Element renderMessagePane(const std::vector<BufferEntry> &entries, int paneHeight) {
    const auto visibleCount = static_cast<std::size_t>(paneHeight);
    const std::size_t shownCount = std::min(entries.size(), visibleCount);
    const std::size_t blankCount = visibleCount - shownCount;
    const std::size_t startIndex = entries.size() - shownCount;

    ftxui::Elements rows;
    rows.reserve(visibleCount);
    for (std::size_t i = 0; i < blankCount; ++i) {
        rows.push_back(singleLine(ftxui::text("")));
    }
    for (std::size_t i = startIndex; i < entries.size(); ++i) {
        rows.push_back(renderEntryRow(entries[i]));
    }
    return ftxui::vbox(std::move(rows)) | ftxui::bgcolor(ftxui::Color::Black);
}

ftxui::Element renderTopicBar(const ViewState &state) {
    const std::string_view target = fallback(state.activeTarget, /*defaultValue=*/"status");
    return singleLine(ftxui::hbox({
               ftxui::text(std::string(target) + ":") | ftxui::bold |
                   ftxui::color(ftxui::Color::Cyan),
               ftxui::text(" "),
               ftxui::text(state.topic) | ftxui::color(ftxui::Color::White),
               ftxui::filler(),
           })) |
           ftxui::bgcolor(ftxui::Color::Blue);
}

ftxui::Element renderNickRow(const std::vector<std::string> &nicks, std::size_t index) {
    if (index >= nicks.size()) {
        return singleLine(ftxui::hbox({
            ftxui::text("|") | ftxui::color(ftxui::Color::Cyan),
            ftxui::filler(),
        }));
    }
    return singleLine(ftxui::hbox({
        ftxui::text("|") | ftxui::color(ftxui::Color::Cyan),
        ftxui::text(" "),
        ftxui::text(nicks[index]) | ftxui::color(ftxui::Color::White),
        ftxui::filler(),
    }));
}

ftxui::Element renderNicklistPane(const std::vector<std::string> &nicks, int paneHeight) {
    const auto visibleCount = static_cast<std::size_t>(paneHeight);
    ftxui::Elements rows;
    rows.reserve(visibleCount);
    for (std::size_t i = 0; i < visibleCount; ++i) {
        rows.push_back(renderNickRow(nicks, i));
    }
    return ftxui::vbox(std::move(rows)) | ftxui::bgcolor(ftxui::Color::Black) |
           ftxui::size(ftxui::WIDTH, ftxui::EQUAL, nicklistWidth);
}

ftxui::Element renderMessageArea(const ViewState &state, int viewportWidth, int paneHeight) {
    if (state.nicks.empty() || viewportWidth < nicklistMinWidth) {
        return renderMessagePane(state.entries, paneHeight);
    }
    const int messageWidth = viewportWidth - nicklistWidth;
    return ftxui::hbox({
        renderMessagePane(state.entries, paneHeight) |
            ftxui::size(ftxui::WIDTH, ftxui::EQUAL, messageWidth),
        renderNicklistPane(state.nicks, paneHeight),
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

ftxui::Element renderStatusSegment(std::string_view value) {
    return ftxui::hbox({
        ftxui::text("[") | ftxui::color(ftxui::Color::CyanLight),
        ftxui::text(value) | ftxui::bold | ftxui::color(ftxui::Color::White),
        ftxui::text("]") | ftxui::color(ftxui::Color::CyanLight),
    });
}

ftxui::Element renderStatusBar(const ViewState &state) {
    const std::string_view clock = fallback(state.clockText, /*defaultValue=*/"--:--");
    const std::string_view nick = fallback(state.nick, /*defaultValue=*/"none");
    const std::string_view target = fallback(state.activeTarget, /*defaultValue=*/"status");
    const std::string_view server = fallback(state.serverName, /*defaultValue=*/"offline");
    const std::string_view connState = connectionStateLabel(state.connectionState);
    const std::string clockSegment = "[" + std::string(clock) + "]";
    const std::string windowTarget =
        formatWindowTarget(state.windowNumber, target, state.channelModes);

    return singleLine(ftxui::hbox({
               ftxui::text(clockSegment) | ftxui::bold | ftxui::color(ftxui::Color::CyanLight),
               ftxui::text(" "),
               renderStatusSegment(nick),
               ftxui::text(" "),
               renderStatusSegment(windowTarget),
               ftxui::text(" "),
               renderStatusSegment(server),
               ftxui::text(" "),
               renderStatusSegment(connState),
               ftxui::filler(),
           })) |
           ftxui::bgcolor(ftxui::Color::Blue);
}

ftxui::Element renderInputBar(const ViewState &state) {
    const std::string_view target = fallback(state.activeTarget, /*defaultValue=*/"status");
    return singleLine(ftxui::hbox({
               ftxui::text("[") | ftxui::color(ftxui::Color::CyanLight),
               ftxui::text(target) | ftxui::bold | ftxui::color(ftxui::Color::White),
               ftxui::text("]") | ftxui::color(ftxui::Color::CyanLight),
               ftxui::text(" "),
               ftxui::text(state.inputText) | ftxui::color(ftxui::Color::White),
               ftxui::filler(),
           })) |
           ftxui::bgcolor(ftxui::Color::Black);
}

ftxui::Element buildDocument(const ViewState &state, ViewportSize viewport) {
    if (viewport.height == 1) {
        return renderInputBar(state);
    }
    if (viewport.height == 2) {
        return ftxui::vbox({
            renderStatusBar(state),
            renderInputBar(state),
        });
    }
    if (!state.topic.empty() && viewport.height >= 4) {
        return ftxui::vbox({
            renderTopicBar(state),
            renderMessageArea(state, viewport.width, viewport.height - 3),
            renderStatusBar(state),
            renderInputBar(state),
        });
    }
    return ftxui::vbox({
        renderMessageArea(state, viewport.width, viewport.height - 2),
        renderStatusBar(state),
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
