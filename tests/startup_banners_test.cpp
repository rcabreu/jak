#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>
#include <irc/app/client.hpp>
#include <irc/core/buffer.hpp>
#include <irc/core/session.hpp>
#include <irc/proto/message.hpp>
#include <irc/tui/banner.hpp>
#include <irc/tui/view.hpp>

using namespace std::chrono_literals;

using irc::app::ConnectConfig;
using irc::app::IrcClient;
using irc::core::BannerLine;
using irc::core::BufferEntry;
using irc::core::ConnectionState;
using irc::core::EntryKind;
using irc::core::formatEntry;
using irc::core::Identity;
using irc::core::plainTextOf;
using irc::core::Session;
using irc::core::StyledSpan;
using irc::core::TextColor;
using irc::proto::Message;
using irc::proto::Prefix;
using irc::tui::randomStartupBanner;
using irc::tui::renderToAnsi;
using irc::tui::renderToString;
using irc::tui::selectStartupBanner;
using irc::tui::StartupBanner;
using irc::tui::startupBannerAt;
using irc::tui::startupBannerCount;
using irc::tui::ViewportSize;
using irc::tui::ViewState;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;

namespace {

Identity defaultIdentity() { return Identity{"alice", "alice", "Alice Example"}; }

std::vector<std::string> plainLinesOf(const std::vector<BannerLine> &lines) {
    std::vector<std::string> out;
    out.reserve(lines.size());
    for (const auto &line : lines) {
        out.push_back(plainTextOf(line));
    }
    return out;
}

std::string joinPlain(const std::vector<BannerLine> &lines) {
    std::string out;
    for (const auto &line : lines) {
        out += plainTextOf(line);
        out.push_back('\n');
    }
    return out;
}

bool isPrintableAsciiLine(std::string_view line) {
    for (const char chr : line) {
        const auto code = static_cast<unsigned char>(chr);
        if (code < 0x20 || code > 0x7e) {
            return false;
        }
    }
    return true;
}

}

TEST_CASE("Startup banner catalog provides 8 distinct colorful pure-ASCII banners",
          "[banners][tui]") {
    REQUIRE(startupBannerCount() == 8);

    std::set<std::string> uniqueNames;
    std::set<std::string> uniqueArt;
    for (std::size_t index = 0; index < startupBannerCount(); ++index) {
        const StartupBanner banner = startupBannerAt(index);
        REQUIRE_FALSE(banner.name.empty());
        REQUIRE(banner.lines.size() >= 8);
        uniqueNames.insert(std::string(banner.name));
        uniqueArt.insert(joinPlain(banner.lines));

        std::set<TextColor> usedColors;
        for (const auto &line : banner.lines) {
            const std::string plain = plainTextOf(line);
            REQUIRE(plain.size() <= 74);
            REQUIRE(isPrintableAsciiLine(plain));
            for (const auto &span : line.spans) {
                if (span.foreground != TextColor::Default) {
                    usedColors.insert(span.foreground);
                }
            }
        }
        REQUIRE(usedColors.size() >= 3);
    }
    REQUIRE(uniqueNames.size() == 8);
    REQUIRE(uniqueArt.size() == 8);

    REQUIRE(startupBannerAt(/*index=*/8) == startupBannerAt(/*index=*/0));
    REQUIRE(startupBannerAt(/*index=*/11) == startupBannerAt(/*index=*/3));

    const StartupBanner seededA = selectStartupBanner(/*seed=*/42);
    const StartupBanner seededB = selectStartupBanner(/*seed=*/42);
    REQUIRE(seededA == seededB);

    std::set<std::string> sampledNames;
    for (std::uint64_t seed = 0; seed < 64; ++seed) {
        sampledNames.insert(std::string(selectStartupBanner(seed).name));
    }
    REQUIRE(sampledNames.size() >= 4);

    const StartupBanner randomBanner = randomStartupBanner();
    REQUIRE(uniqueNames.contains(std::string(randomBanner.name)));
}

TEST_CASE("EntryKind::Banner formats verbatim and renders multi-color ANSI spans",
          "[banners][tui][core]") {
    const BannerLine sampleLine{{
        StyledSpan{"-=[ ", TextColor::CyanLight, true},
        StyledSpan{"jak", TextColor::White, true},
        StyledSpan{" ]=-", TextColor::YellowLight, false},
    }};
    const std::string plain = plainTextOf(sampleLine);
    REQUIRE(plain == "-=[ jak ]=-");

    const BufferEntry coloredEntry{EntryKind::Banner, "", plain, sampleLine.spans};
    const BufferEntry fallbackEntry{EntryKind::Banner, "", plain};
    REQUIRE(formatEntry(coloredEntry) == "-=[ jak ]=-");
    REQUIRE(formatEntry(fallbackEntry) == "-=[ jak ]=-");

    ViewState coloredState;
    coloredState.clockText = "12:00";
    coloredState.activeTarget = "status";
    coloredState.entries = {coloredEntry};

    ViewState fallbackState = coloredState;
    fallbackState.entries = {fallbackEntry};

    const std::string plainFrame = renderToString(coloredState, ViewportSize{80, 5});
    REQUIRE(plainFrame.find("-=[ jak ]=-") != std::string::npos);
    REQUIRE(plainFrame.find("*** -=[ jak ]=-") == std::string::npos);

    const std::string coloredAnsi = renderToAnsi(coloredState, ViewportSize{80, 5});
    const std::string fallbackAnsi = renderToAnsi(fallbackState, ViewportSize{80, 5});
    REQUIRE(coloredAnsi.find("\x1b[") != std::string::npos);
    REQUIRE(coloredAnsi != fallbackAnsi);

    for (std::size_t index = 0; index < startupBannerCount(); ++index) {
        const StartupBanner banner = startupBannerAt(index);
        ViewState bannerState;
        bannerState.activeTarget = "status";
        for (const auto &line : banner.lines) {
            bannerState.entries.push_back(
                BufferEntry{EntryKind::Banner, "", plainTextOf(line), line.spans});
        }
        const std::string ansi = renderToAnsi(bannerState, ViewportSize{80, 14});
        REQUIRE(ansi.find("\x1b[") != std::string::npos);
    }
}

TEST_CASE("Session and IrcClient display startup banners at top of status offline and online",
          "[banners]") {
    const StartupBanner chromeBanner = startupBannerAt(/*index=*/0);
    const auto chromePlain = plainLinesOf(chromeBanner.lines);

    Session session(defaultIdentity());
    (void)session.onConnected(chromeBanner.lines);
    (void)session.onMessage(Message{{},
                                    Prefix{"fake.irc", std::nullopt, std::nullopt},
                                    "001",
                                    {"alice", "Welcome to FakeIRC"}});

    const auto *statusBuf = session.buffer(/*target=*/"status");
    REQUIRE(statusBuf != nullptr);
    const auto sessionLines = statusBuf->formattedLines();
    REQUIRE(sessionLines.size() == chromePlain.size() + 1);
    for (std::size_t i = 0; i < chromePlain.size(); ++i) {
        REQUIRE(sessionLines[i] == chromePlain[i]);
    }
    REQUIRE(sessionLines.back() == "*** Welcome to FakeIRC");
    REQUIRE(statusBuf->entries().front().kind == EntryKind::Banner);
    REQUIRE_FALSE(statusBuf->entries().front().spans.empty());

    IrcClient offlineClient;
    offlineClient.appendBannerLines(chromeBanner.lines);
    REQUIRE(offlineClient.bufferLines(/*target=*/"status") == chromePlain);
    REQUIRE(offlineClient.viewState(/*clockText=*/"12:00").entries.size() == chromePlain.size());

    const StartupBanner synthBanner = startupBannerAt(/*index=*/2);
    const auto synthPlain = plainLinesOf(synthBanner.lines);
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
        SendLine{":fake.irc 001 alice :Welcome to FakeIRC"},
    };
    FakeIrcServer server(std::move(script));
    IrcClient onlineClient;

    ConnectConfig config;
    config.host = server.host();
    config.port = server.port();
    config.identity = defaultIdentity();
    config.startupBanner = synthBanner.lines;

    REQUIRE(onlineClient.connect(config).has_value());
    REQUIRE(onlineClient.waitForState(ConnectionState::Registered, /*timeout=*/2000ms));
    REQUIRE(onlineClient.waitForBufferCount(/*target=*/"status", synthPlain.size() + 1,
                                            /*timeout=*/2000ms));

    const auto onlineLines = onlineClient.bufferLines(/*target=*/"status");
    REQUIRE(onlineLines.size() == synthPlain.size() + 1);
    for (std::size_t i = 0; i < synthPlain.size(); ++i) {
        REQUIRE(onlineLines[i] == synthPlain[i]);
    }
    REQUIRE(onlineLines.back() == "*** Welcome to FakeIRC");
}
