#include <irc/tui/banner.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace irc::tui {
namespace {

using irc::core::BannerLine;
using irc::core::StyledSpan;
using irc::core::TextColor;

StyledSpan sp(std::string_view text, TextColor color, bool bold = false) {
    return StyledSpan{std::string(text), color, bold};
}

StartupBanner bitchxChromeBanner() {
    return StartupBanner{
        "bitchx-chrome",
        {
            BannerLine{{sp("          .  ", TextColor::GrayDark),
                        sp("*", TextColor::YellowLight, /*bold=*/true),
                        sp("          .                ", TextColor::GrayDark),
                        sp("*", TextColor::White, /*bold=*/true),
                        sp("           .", TextColor::GrayDark)}},
            BannerLine{{sp("       _________        _______       ___       ____", TextColor::White,
                           /*bold=*/true)}},
            BannerLine{{sp("      /        /", TextColor::CyanLight, /*bold=*/true),
                        sp("|", TextColor::BlueLight, /*bold=*/true),
                        sp("     /       /", TextColor::CyanLight, /*bold=*/true),
                        sp("|", TextColor::BlueLight, /*bold=*/true),
                        sp("     /  /", TextColor::CyanLight, /*bold=*/true),
                        sp("|", TextColor::BlueLight, /*bold=*/true),
                        sp("    /   /", TextColor::CyanLight, /*bold=*/true),
                        sp("|", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{{sp("     /_____   / ", TextColor::CyanLight, /*bold=*/true),
                        sp("|", TextColor::Blue, /*bold=*/true),
                        sp("    /  ___  / ", TextColor::CyanLight, /*bold=*/true),
                        sp("|", TextColor::Blue, /*bold=*/true),
                        sp("    /  / ", TextColor::CyanLight, /*bold=*/true),
                        sp("/", TextColor::Blue, /*bold=*/true),
                        sp("  /   / ", TextColor::CyanLight, /*bold=*/true),
                        sp("/", TextColor::Blue, /*bold=*/true),
                        sp("    *", TextColor::YellowLight, /*bold=*/true)}},
            BannerLine{
                {sp("          /  / ", TextColor::Cyan), sp("/", TextColor::Blue, /*bold=*/true),
                 sp("    /  /__/ / ", TextColor::Cyan), sp("/", TextColor::Blue, /*bold=*/true),
                 sp("    /  / ", TextColor::Cyan), sp("/", TextColor::Blue, /*bold=*/true),
                 sp(" /   / ", TextColor::Cyan), sp("/", TextColor::Blue, /*bold=*/true)}},
            BannerLine{
                {sp("         /  / ", TextColor::Cyan), sp("/", TextColor::Blue, /*bold=*/true),
                 sp("    /  ___  / ", TextColor::Cyan), sp("/", TextColor::Blue, /*bold=*/true),
                 sp("    /  / ", TextColor::Cyan), sp("|", TextColor::Blue, /*bold=*/true),
                 sp("/   / ", TextColor::Cyan), sp("/", TextColor::Blue, /*bold=*/true)}},
            BannerLine{{sp("     ___/  / ", TextColor::BlueLight, /*bold=*/true),
                        sp("/", TextColor::Blue),
                        sp("    /  / /| / ", TextColor::BlueLight, /*bold=*/true),
                        sp("/", TextColor::Blue),
                        sp(R"(    /  /   \  \ )", TextColor::BlueLight, /*bold=*/true),
                        sp(R"(\)", TextColor::Blue), sp("     .", TextColor::GrayDark)}},
            BannerLine{{sp("    /     / ", TextColor::BlueLight, /*bold=*/true),
                        sp("/", TextColor::Blue),
                        sp("    /  / / |/ ", TextColor::BlueLight, /*bold=*/true),
                        sp("/", TextColor::Blue),
                        sp(R"(    /  / /\  \  \ )", TextColor::BlueLight, /*bold=*/true),
                        sp(R"(\)", TextColor::Blue)}},
            BannerLine{
                {sp("   /_____/ ", TextColor::Blue, /*bold=*/true), sp("/", TextColor::GrayDark),
                 sp("    /__/ /  /_", TextColor::Blue, /*bold=*/true), sp("/", TextColor::GrayDark),
                 sp(R"(    /__/ /  \  \__\ )", TextColor::Blue, /*bold=*/true),
                 sp(R"(\)", TextColor::GrayDark)}},
            BannerLine{
                {sp(R"(   |_____|/     |__|/          |__|/    \____|/)", TextColor::GrayDark)}},
            BannerLine{{sp("   -=[ ", TextColor::CyanLight, /*bold=*/true),
                        sp("jak 0.1.0", TextColor::White, /*bold=*/true),
                        sp(" ]==[ ", TextColor::CyanLight, /*bold=*/true),
                        sp("classic BitchX-style IRC", TextColor::YellowLight, /*bold=*/true),
                        sp(" ]==[ ", TextColor::CyanLight, /*bold=*/true),
                        sp("C++23", TextColor::White, /*bold=*/true),
                        sp(" ]=-", TextColor::CyanLight, /*bold=*/true)}},
        },
    };
}

StartupBanner infernoBanner() {
    return StartupBanner{
        "inferno",
        {
            BannerLine{{sp("             )     (          )   (          )     (", TextColor::Red,
                           /*bold=*/true)}},
            BannerLine{{sp(R"(          ( /(  )  )\ )    ( /(   )\ )    ( /(  )  )\ ))",
                           TextColor::RedLight, /*bold=*/true)}},
            BannerLine{{sp(R"(           )\())/( (()/(    )\())(()/(     )\())/( (()/( )",
                           TextColor::YellowLight, /*bold=*/true)}},
            BannerLine{{sp(R"(         ============      /  __  \       |  |   /  /)",
                           TextColor::White, /*bold=*/true)}},
            BannerLine{{sp(R"(              |  |        /  /  \  \      |  |  /  /)",
                           TextColor::YellowLight, /*bold=*/true)}},
            BannerLine{{sp(R"(              |  |       /  /____\  \     |  | /  /)",
                           TextColor::Yellow, /*bold=*/true)}},
            BannerLine{{sp(R"(         ____ |  |      /   ______   \    |  |<  <)",
                           TextColor::Yellow, /*bold=*/true)}},
            BannerLine{{sp(R"(        |    \|  |     /   /      \   \   |  | \  \)",
                           TextColor::RedLight, /*bold=*/true)}},
            BannerLine{{sp(R"(         \_______/    /___/        \___\  |__|  \__\)",
                           TextColor::Red, /*bold=*/true)}},
            BannerLine{{sp("     ~~*~~ ", TextColor::Red, /*bold=*/true),
                        sp("[ ", TextColor::RedLight, /*bold=*/true),
                        sp("jak :: forged in fire, built for IRC", TextColor::YellowLight,
                           /*bold=*/true),
                        sp(" ]", TextColor::RedLight, /*bold=*/true),
                        sp(" ~~*~~", TextColor::Red, /*bold=*/true)}},
        },
    };
}

StartupBanner synthwaveBanner() {
    return StartupBanner{
        "synthwave",
        {
            BannerLine{{sp("   .=========================================================.",
                           TextColor::MagentaLight, /*bold=*/true)}},
            BannerLine{{sp("   |", TextColor::MagentaLight, /*bold=*/true),
                        sp("     .::::::.       .:::::.      .:::.     .:::.         ",
                           TextColor::MagentaLight, /*bold=*/true),
                        sp("|", TextColor::MagentaLight, /*bold=*/true)}},
            BannerLine{{sp("   |", TextColor::MagentaLight, /*bold=*/true),
                        sp("     `':::'''      .:::':::.     `:::'    .:::'   ",
                           TextColor::MagentaLight, /*bold=*/true),
                        sp("*", TextColor::White, /*bold=*/true), sp("      ", TextColor::Magenta),
                        sp("|", TextColor::MagentaLight, /*bold=*/true)}},
            BannerLine{{sp("   |", TextColor::Magenta),
                        sp("        :::       .::'   '::.     :::   .:::'            ",
                           TextColor::Magenta, /*bold=*/true),
                        sp("|", TextColor::Magenta)}},
            BannerLine{{sp("   |", TextColor::YellowLight, /*bold=*/true),
                        sp("  ~~~~~~", TextColor::YellowLight, /*bold=*/true),
                        sp(":::", TextColor::White, /*bold=*/true),
                        sp("~~~~~~", TextColor::YellowLight, /*bold=*/true),
                        sp(":::=======:::", TextColor::White, /*bold=*/true),
                        sp("~~~~", TextColor::YellowLight, /*bold=*/true),
                        sp(":::~::::'", TextColor::White, /*bold=*/true),
                        sp("~~~~~~~~~~~~  ", TextColor::YellowLight, /*bold=*/true),
                        sp("|", TextColor::YellowLight, /*bold=*/true)}},
            BannerLine{{sp("   |", TextColor::CyanLight, /*bold=*/true),
                        sp("    .:: :::      :::       :::    :::  ':::.       ",
                           TextColor::CyanLight, /*bold=*/true),
                        sp(".", TextColor::White, /*bold=*/true), sp("     ", TextColor::Cyan),
                        sp("|", TextColor::CyanLight, /*bold=*/true)}},
            BannerLine{{sp("   |", TextColor::CyanLight, /*bold=*/true),
                        sp("    '::.:::      :::       :::    :::   ':::.            ",
                           TextColor::CyanLight, /*bold=*/true),
                        sp("|", TextColor::CyanLight, /*bold=*/true)}},
            BannerLine{{sp("   |", TextColor::Cyan),
                        sp("     '::::'     .:::.     .:::.  .:::.   '::::.          ",
                           TextColor::Cyan, /*bold=*/true),
                        sp("|", TextColor::Cyan)}},
            BannerLine{{sp("   |", TextColor::BlueLight, /*bold=*/true),
                        sp(R"(  /\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\   )",
                           TextColor::BlueLight, /*bold=*/true),
                        sp("|", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{{sp("   '======[ ", TextColor::MagentaLight, /*bold=*/true),
                        sp("jak IRC", TextColor::CyanLight, /*bold=*/true),
                        sp(" ]======[ ", TextColor::MagentaLight, /*bold=*/true),
                        sp("neon synthwave edition", TextColor::YellowLight, /*bold=*/true),
                        sp(" ]========'", TextColor::MagentaLight, /*bold=*/true)}},
        },
    };
}

StartupBanner matrixRainBanner() {
    return StartupBanner{
        "matrix-rain",
        {
            BannerLine{{sp("     0  1   0      1   0   1     0     1    0   1    0",
                           TextColor::GrayDark)}},
            BannerLine{
                {sp("     1  :  ", TextColor::Green),
                 sp("____", TextColor::GreenLight, /*bold=*/true), sp("1   0  ", TextColor::Green),
                 sp("____", TextColor::GreenLight, /*bold=*/true),
                 sp("   1   :  ", TextColor::Green),
                 sp("___", TextColor::GreenLight, /*bold=*/true), sp("0   ", TextColor::Green),
                 sp("___", TextColor::GreenLight, /*bold=*/true),
                 sp("  :    1", TextColor::Green)}},
            BannerLine{
                {sp("     :    ", TextColor::Green), sp("|    |", TextColor::White, /*bold=*/true),
                 sp("  :  ", TextColor::Green), sp(R"(/    \)", TextColor::White, /*bold=*/true),
                 sp("  :  1  ", TextColor::Green),
                 sp("|   |  /   /", TextColor::White, /*bold=*/true),
                 sp(" 0    :", TextColor::Green)}},
            BannerLine{{sp("     0    ", TextColor::GrayDark),
                        sp("|    |", TextColor::GreenLight, /*bold=*/true),
                        sp("    ", TextColor::Green),
                        sp(R"(/  /\  \)", TextColor::GreenLight, /*bold=*/true),
                        sp("    0  ", TextColor::GrayDark),
                        sp("|   | /   /", TextColor::GreenLight, /*bold=*/true),
                        sp("  :    0", TextColor::GrayDark)}},
            BannerLine{{sp("     1    ", TextColor::Green),
                        sp("|    |", TextColor::GreenLight, /*bold=*/true),
                        sp("   ", TextColor::Green),
                        sp(R"(/  /__\  \)", TextColor::GreenLight, /*bold=*/true),
                        sp("   1  ", TextColor::Green),
                        sp("|   |/   /", TextColor::GreenLight, /*bold=*/true),
                        sp("   1    .", TextColor::Green)}},
            BannerLine{
                {sp("     :  ", TextColor::GrayDark),
                 sp("__|    |", TextColor::GreenLight, /*bold=*/true), sp("  ", TextColor::Green),
                 sp(R"(/   ____   \)", TextColor::GreenLight, /*bold=*/true),
                 sp("  :  ", TextColor::GrayDark), sp("|       <", TextColor::White, /*bold=*/true),
                 sp("    0", TextColor::Green)}},
            BannerLine{{sp("     0 ", TextColor::Green),
                        sp("|  |    |", TextColor::Green, /*bold=*/true), sp(" ", TextColor::Green),
                        sp(R"(/   /    \   \)", TextColor::Green, /*bold=*/true),
                        sp(" 0  ", TextColor::Green),
                        sp(R"(|   |\   \)", TextColor::Green, /*bold=*/true),
                        sp("   :    1", TextColor::GrayDark)}},
            BannerLine{{sp("     1  ", TextColor::Green),
                        sp(R"(\______|)", TextColor::Green, /*bold=*/true),
                        sp(R"(/___/      \___\)", TextColor::Green, /*bold=*/true),
                        sp("1  ", TextColor::GrayDark),
                        sp(R"(|___| \___\)", TextColor::Green, /*bold=*/true),
                        sp("  1    0", TextColor::Green)}},
            BannerLine{{sp("     .   :   0    :    1    0   :    1    :   0   :  .",
                           TextColor::GrayDark)}},
            BannerLine{{sp("     [01]>> ", TextColor::Green, /*bold=*/true),
                        sp("jak IRC", TextColor::White, /*bold=*/true),
                        sp(" // ", TextColor::GreenLight, /*bold=*/true),
                        sp("follow the white rabbit", TextColor::GreenLight),
                        sp(" <<[10]", TextColor::Green, /*bold=*/true)}},
        },
    };
}

StartupBanner ansiBlocksBanner() {
    return StartupBanner{
        "ansi-blocks",
        {
            BannerLine{{sp("       ========.     .======.     ====.    .====.", TextColor::White,
                           /*bold=*/true)}},
            BannerLine{{sp("       `###", TextColor::CyanLight, /*bold=*/true),
                        sp("====:", TextColor::White, /*bold=*/true),
                        sp("    .########.", TextColor::CyanLight, /*bold=*/true),
                        sp("    ####", TextColor::CyanLight, /*bold=*/true),
                        sp(":", TextColor::Magenta),
                        sp("   .####'", TextColor::CyanLight, /*bold=*/true)}},
            BannerLine{
                {sp("          ###", TextColor::CyanLight, /*bold=*/true),
                 sp("::", TextColor::Magenta), sp("    .####", TextColor::CyanLight, /*bold=*/true),
                 sp("::", TextColor::Magenta), sp("####.", TextColor::CyanLight, /*bold=*/true),
                 sp("   ####", TextColor::CyanLight, /*bold=*/true), sp(":", TextColor::Magenta),
                 sp("  .####'", TextColor::CyanLight, /*bold=*/true)}},
            BannerLine{{sp("          ###", TextColor::Cyan, /*bold=*/true),
                        sp("::", TextColor::Magenta),
                        sp("    ####", TextColor::Cyan, /*bold=*/true),
                        sp(":  :", TextColor::Magenta), sp("####", TextColor::Cyan, /*bold=*/true),
                        sp("   ####", TextColor::Cyan, /*bold=*/true), sp(":", TextColor::Magenta),
                        sp(".####'", TextColor::Cyan, /*bold=*/true)}},
            BannerLine{{sp("      .==.", TextColor::White, /*bold=*/true),
                        sp("###", TextColor::Cyan, /*bold=*/true), sp("::", TextColor::Magenta),
                        sp("    ############", TextColor::Cyan, /*bold=*/true),
                        sp("   #########'", TextColor::Cyan, /*bold=*/true)}},
            BannerLine{
                {sp("      ###.###", TextColor::BlueLight, /*bold=*/true),
                 sp("::", TextColor::GrayDark), sp("    ####", TextColor::BlueLight, /*bold=*/true),
                 sp("::::", TextColor::Magenta), sp("####", TextColor::BlueLight, /*bold=*/true),
                 sp("   ####", TextColor::BlueLight, /*bold=*/true), sp(":'", TextColor::Magenta),
                 sp("####.", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{
                {sp("      `######", TextColor::BlueLight, /*bold=*/true),
                 sp("::", TextColor::GrayDark), sp("    ####", TextColor::BlueLight, /*bold=*/true),
                 sp(":  :", TextColor::GrayDark), sp("####", TextColor::BlueLight, /*bold=*/true),
                 sp("   ####", TextColor::BlueLight, /*bold=*/true), sp(":", TextColor::GrayDark),
                 sp("  '####.", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{{sp("       `=====''    `==='  `==='   `==='   `===='", TextColor::GrayDark,
                           /*bold=*/true)}},
            BannerLine{{sp("      * * *  ", TextColor::YellowLight, /*bold=*/true),
                        sp("jak", TextColor::White, /*bold=*/true),
                        sp(" // ", TextColor::CyanLight, /*bold=*/true),
                        sp("underground console irc client", TextColor::Cyan),
                        sp("  * * *", TextColor::YellowLight, /*bold=*/true)}},
        },
    };
}

StartupBanner toxicAcidBanner() {
    return StartupBanner{
        "toxic-acid",
        {
            BannerLine{{sp("      ~  ", TextColor::Green),
                        sp("*", TextColor::YellowLight, /*bold=*/true),
                        sp("     +", TextColor::GreenLight, /*bold=*/true),
                        sp("         ~      ", TextColor::Green),
                        sp("*", TextColor::YellowLight, /*bold=*/true),
                        sp("      +        ~", TextColor::Green)}},
            BannerLine{{sp("          @@@@@@     @@@@@@     @@@   @@@", TextColor::YellowLight,
                           /*bold=*/true)}},
            BannerLine{{sp("             @@@    @@@  @@@    @@@  @@@", TextColor::GreenLight,
                           /*bold=*/true)}},
            BannerLine{{sp("             @@@    @@@  @@@    @@@ @@@", TextColor::GreenLight,
                           /*bold=*/true)}},
            BannerLine{{sp("             @@@    @@@@@@@@    @@@@@@       ", TextColor::GreenLight,
                           /*bold=*/true),
                        sp("+  *", TextColor::YellowLight, /*bold=*/true)}},
            BannerLine{
                {sp("       @@@   @@@    @@@  @@@    @@@ @@@", TextColor::Green, /*bold=*/true)}},
            BannerLine{{sp("       @@@   @@@    @@@  @@@    @@@  @@@    ", TextColor::Green,
                           /*bold=*/true),
                        sp("*", TextColor::YellowLight, /*bold=*/true)}},
            BannerLine{{sp("        @@@@@@@     @@@  @@@    @@@   @@@      ", TextColor::Green),
                        sp("~", TextColor::GrayDark)}},
            BannerLine{{sp("       =========   ====  ====  ====   ====", TextColor::Yellow,
                           /*bold=*/true)}},
            BannerLine{{sp("      [!] ", TextColor::YellowLight, /*bold=*/true),
                        sp("jak IRC", TextColor::White, /*bold=*/true),
                        sp(" :: ", TextColor::GreenLight, /*bold=*/true),
                        sp("radioactive speed, zero bloat", TextColor::GreenLight),
                        sp(" [!]", TextColor::YellowLight, /*bold=*/true)}},
        },
    };
}

StartupBanner royalGoldBanner() {
    return StartupBanner{
        "royal-gold",
        {
            BannerLine{{sp("                     *  ", TextColor::White, /*bold=*/true),
                        sp(R"(/\)", TextColor::YellowLight, /*bold=*/true),
                        sp("  *", TextColor::White, /*bold=*/true)}},
            BannerLine{{sp("                 .===", TextColor::Yellow, /*bold=*/true),
                        sp("<>====<>", TextColor::YellowLight, /*bold=*/true),
                        sp("===.", TextColor::Yellow, /*bold=*/true)}},
            BannerLine{{sp("        .--------'                '--------.", TextColor::BlueLight,
                           /*bold=*/true)}},
            BannerLine{{sp("       /      ", TextColor::BlueLight, /*bold=*/true),
                        sp("_____    ____    __   __", TextColor::White, /*bold=*/true),
                        sp(R"(      \)", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{{sp("      |      ", TextColor::BlueLight, /*bold=*/true),
                        sp(R"(|___  |  / __ \  |  | / /)", TextColor::YellowLight, /*bold=*/true),
                        sp("       |", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{{sp("      |          ", TextColor::BlueLight, /*bold=*/true),
                        sp(R"(| | / /__\ \ |  |/ /)", TextColor::YellowLight, /*bold=*/true),
                        sp("        |", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{{sp("      |    ", TextColor::Blue, /*bold=*/true),
                        sp("__    | ||  ____  ||    <", TextColor::Yellow, /*bold=*/true),
                        sp("         |", TextColor::Blue, /*bold=*/true)}},
            BannerLine{{sp("      |   ", TextColor::Blue, /*bold=*/true),
                        sp(R"(|  |___| || |    | ||  |\ \)", TextColor::Yellow, /*bold=*/true),
                        sp("        |", TextColor::Blue, /*bold=*/true)}},
            BannerLine{{sp(R"(       \   )", TextColor::Blue, /*bold=*/true),
                        sp(R"(\______/ |_|    |_||__| \_\)", TextColor::Yellow),
                        sp("      /", TextColor::Blue, /*bold=*/true)}},
            BannerLine{{sp("        '--------.    ", TextColor::BlueLight, /*bold=*/true),
                        sp("jak  IRC", TextColor::CyanLight, /*bold=*/true),
                        sp("    .--------'", TextColor::BlueLight, /*bold=*/true)}},
            BannerLine{{sp("                 '===", TextColor::Yellow, /*bold=*/true),
                        sp("<>====<>", TextColor::YellowLight, /*bold=*/true),
                        sp("==='", TextColor::Yellow, /*bold=*/true)}},
        },
    };
}

StartupBanner razorCrimsonBanner() {
    return StartupBanner{
        "razor-crimson",
        {
            BannerLine{{sp("   ///          ", TextColor::GrayDark),
                        sp(R"(_____          /\             ___      ___)", TextColor::White,
                           /*bold=*/true)}},
            BannerLine{{sp("   ///         ", TextColor::GrayDark),
                        sp(R"(/____/         /  \           /  /    /  /)", TextColor::White,
                           /*bold=*/true)}},
            BannerLine{{sp("   ===            ", TextColor::Red, /*bold=*/true),
                        sp(R"(/  /       / /\ \         /  /   /  /)", TextColor::RedLight,
                           /*bold=*/true)}},
            BannerLine{{sp("                 ", TextColor::Red),
                        sp(R"(/  /       / /__\ \       /  /  /  /)", TextColor::RedLight,
                           /*bold=*/true)}},
            BannerLine{
                {sp("           __   ", TextColor::RedLight, /*bold=*/true),
                 sp(R"(/  /       /  ____  \     /  / <  <)", TextColor::RedLight, /*bold=*/true)}},
            BannerLine{{sp(R"(          / /__/  /       /  /    \  \   /  /   \  \)",
                           TextColor::Red, /*bold=*/true)}},
            BannerLine{{sp(R"(         /_______/       /__/      \__\ /__/     \__\  )",
                           TextColor::Red, /*bold=*/true),
                        sp("===", TextColor::GrayDark)}},
            BannerLine{{sp("   <<<================[ ", TextColor::RedLight, /*bold=*/true),
                        sp("jak IRC", TextColor::White, /*bold=*/true),
                        sp(" // ", TextColor::Red, /*bold=*/true),
                        sp("razor sharp", TextColor::GrayLight, /*bold=*/true),
                        sp(" ]=======///", TextColor::RedLight, /*bold=*/true)}},
        },
    };
}

using BannerBuilder = StartupBanner (*)();

constexpr std::array<BannerBuilder, 8> bannerBuilders{{
    bitchxChromeBanner,
    infernoBanner,
    synthwaveBanner,
    matrixRainBanner,
    ansiBlocksBanner,
    toxicAcidBanner,
    royalGoldBanner,
    razorCrimsonBanner,
}};

}

std::size_t startupBannerCount() { return bannerBuilders.size(); }

StartupBanner startupBannerAt(std::size_t index) {
    return bannerBuilders[index % bannerBuilders.size()]();
}

StartupBanner selectStartupBanner(std::uint64_t seed) {
    std::mt19937_64 generator(seed);
    std::uniform_int_distribution<std::size_t> dist(/*a=*/0, bannerBuilders.size() - 1);
    return startupBannerAt(dist(generator));
}

StartupBanner randomStartupBanner() {
    std::random_device device;
    const std::uint64_t high = static_cast<std::uint64_t>(device());
    const std::uint64_t low = static_cast<std::uint64_t>(device());
    return selectStartupBanner((high << 32) ^ low);
}

}
