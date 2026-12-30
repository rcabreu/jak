#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include <irc/core/buffer.hpp>

namespace irc::tui {

struct StartupBanner {
    std::string_view name;
    std::vector<irc::core::BannerLine> lines;
    bool operator==(const StartupBanner &) const = default;
};

[[nodiscard]] std::size_t startupBannerCount();
[[nodiscard]] StartupBanner startupBannerAt(std::size_t index);
[[nodiscard]] StartupBanner selectStartupBanner(std::uint64_t seed);
[[nodiscard]] StartupBanner randomStartupBanner();

}
