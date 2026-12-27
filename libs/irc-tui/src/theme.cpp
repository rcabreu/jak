#include <irc/tui/theme.hpp>

#include <array>
#include <irc/core/session.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace irc::tui {
namespace {

Theme matrixTheme() {
    return Theme{
        "matrix",
        ThemeColor::Black,
        ThemeColor::Green,
        ThemeColor::GrayLight,
        ThemeColor::GreenLight,
        ThemeColor::White,
        ThemeColor::GrayDark,
        ThemeColor::GreenLight,
        ThemeColor::White,
        ThemeColor::Black,
        ThemeColor::GreenLight,
        ThemeColor::Green,
    };
}

Theme amberTheme() {
    return Theme{
        "amber",
        ThemeColor::Black,
        ThemeColor::YellowLight,
        ThemeColor::GrayLight,
        ThemeColor::Yellow,
        ThemeColor::White,
        ThemeColor::Red,
        ThemeColor::YellowLight,
        ThemeColor::White,
        ThemeColor::Black,
        ThemeColor::YellowLight,
        ThemeColor::YellowLight,
    };
}

}

Theme defaultBitchxTheme() {
    return Theme{
        "bitchx",          ThemeColor::Black, ThemeColor::White,     ThemeColor::GrayLight,
        ThemeColor::Cyan,  ThemeColor::White, ThemeColor::Blue,      ThemeColor::CyanLight,
        ThemeColor::White, ThemeColor::Black, ThemeColor::CyanLight, ThemeColor::White,
    };
}

std::optional<Theme> themeByName(std::string_view name) {
    using ThemeFactory = Theme (*)();
    constexpr std::array<std::pair<std::string_view, ThemeFactory>, 3> themes{{
        {"bitchx", defaultBitchxTheme},
        {"matrix", matrixTheme},
        {"amber", amberTheme},
    }};
    const std::string lower = irc::core::toAsciiLower(name);
    for (const auto &[themeName, factory] : themes) {
        if (lower == themeName) {
            return factory();
        }
    }
    return std::nullopt;
}

std::optional<ThemeColor> parseThemeColor(std::string_view name) {
    constexpr std::array<std::pair<std::string_view, ThemeColor>, 16> colors{{
        {"black", ThemeColor::Black},
        {"red", ThemeColor::Red},
        {"green", ThemeColor::Green},
        {"yellow", ThemeColor::Yellow},
        {"blue", ThemeColor::Blue},
        {"magenta", ThemeColor::Magenta},
        {"cyan", ThemeColor::Cyan},
        {"gray_light", ThemeColor::GrayLight},
        {"gray_dark", ThemeColor::GrayDark},
        {"red_light", ThemeColor::RedLight},
        {"green_light", ThemeColor::GreenLight},
        {"yellow_light", ThemeColor::YellowLight},
        {"blue_light", ThemeColor::BlueLight},
        {"magenta_light", ThemeColor::MagentaLight},
        {"cyan_light", ThemeColor::CyanLight},
        {"white", ThemeColor::White},
    }};
    const std::string lower = irc::core::toAsciiLower(name);
    for (const auto &[colorName, color] : colors) {
        if (lower == colorName) {
            return color;
        }
    }
    return std::nullopt;
}

}
