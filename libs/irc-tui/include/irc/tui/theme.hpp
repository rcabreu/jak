#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace irc::tui {

enum class ThemeColor {
    Black,
    Red,
    Green,
    Yellow,
    Blue,
    Magenta,
    Cyan,
    GrayLight,
    GrayDark,
    RedLight,
    GreenLight,
    YellowLight,
    BlueLight,
    MagentaLight,
    CyanLight,
    White,
};

struct Theme {
    std::string name;
    ThemeColor background;
    ThemeColor text;
    ThemeColor systemText;
    ThemeColor accent;
    ThemeColor sender;
    ThemeColor barBackground;
    ThemeColor barAccent;
    ThemeColor barText;
    ThemeColor inputBackground;
    ThemeColor inputAccent;
    ThemeColor inputText;
    bool operator==(const Theme &) const = default;
};

[[nodiscard]] Theme defaultBitchxTheme();
[[nodiscard]] std::optional<Theme> themeByName(std::string_view name);
[[nodiscard]] std::optional<ThemeColor> parseThemeColor(std::string_view name);

}
