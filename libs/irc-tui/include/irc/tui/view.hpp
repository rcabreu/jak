#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include <irc/core/buffer.hpp>
#include <irc/core/session.hpp>
#include <irc/tui/theme.hpp>

namespace irc::tui {

struct ViewState {
    std::string clockText;
    std::string nick;
    std::size_t windowNumber = 1;
    std::string activeTarget;
    std::string serverName;
    irc::core::ConnectionState connectionState = irc::core::ConnectionState::Disconnected;
    std::vector<irc::core::BufferEntry> entries;
    std::string inputText;
    std::string topic;
    std::string channelModes;
    std::vector<std::string> nicks;
    std::size_t scrollOffset = 0;
    std::size_t nicklistOffset = 0;
    Theme theme = defaultBitchxTheme();
    std::string mentionChannel{};
};

struct ViewportSize {
    int width = 80;
    int height = 24;
};

[[nodiscard]] std::string renderToString(const ViewState &state, ViewportSize viewport);
[[nodiscard]] std::string renderToAnsi(const ViewState &state, ViewportSize viewport);

}
