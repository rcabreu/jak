# 018 Colorful startup ASCII art banners

## Goal

Display one of 8 distinct, multi-color BitchX-inspired `jak` ASCII art banners chosen at random in the startup `status` window every time the interactive CLI launches.

## Architecture and data shape

`libs/irc-core` adds `EntryKind::Banner`, a pure 16-color `TextColor` enum, `StyledSpan`, and `BannerLine` so multi-color ASCII art lives cleanly in `TextBuffer` with zero FTXUI dependency and clean plain-text formatting for `/copy` and snapshot tests. `libs/irc-tui` owns the pure banner catalog (`libs/irc-tui/include/irc/tui/banner.hpp`, `src/banner.cpp`) with 8 detailed multi-color pure-ASCII banners (`bitchx-chrome`, `inferno`, `synthwave`, `matrix-rain`, `ansi-blocks`, `toxic-acid`, `royal-gold`, `razor-crimson`), deterministic index/seed selection, and per-span colored rendering for `EntryKind::Banner` in `view.cpp`. `apps/irc-app` selects one banner randomly on interactive startup (seeded via `std::random_device`) and wires it into `ConnectConfig::startupBanner` (when connecting) or `IrcClient::appendBannerLines()` (when launching offline).

1. Multi-color banner buffer entries in `libs/irc-core` (`libs/irc-core/include/irc/core/buffer.hpp`, `src/buffer.cpp`, `include/irc/core/session.hpp`, `src/session.cpp`):
   - Add `EntryKind::Banner` to `EntryKind`.
   - Add pure `enum class TextColor` (`Default`, plus the 16 standard ANSI colors `Black`..`White`), `struct StyledSpan { std::string text; TextColor foreground = TextColor::Default; bool bold = false; };`, `struct BannerLine { std::vector<StyledSpan> spans; };`, and `[[nodiscard]] std::string plainTextOf(const BannerLine &line);`.
   - Extend `BufferEntry` with defaulted `std::vector<StyledSpan> spans{};` (backwards-compatible with all existing aggregate initializations).
   - `formatEntry(EntryKind::Banner)` returns `entry.text` verbatim (no `"*** "` prefix).
   - Add `void Session::appendBannerLines(const std::vector<BannerLine> &lines);` to append each `BannerLine` to `status` as `BufferEntry{EntryKind::Banner, "", plainTextOf(line), line.spans}`.
   - Extend `Session::onConnected(const std::vector<BannerLine> &startupBanner = {})` so startup banner lines are inserted at the top of `status` right after `buffers_.clear()`, before any server `NOTICE`/`001`/MOTD lines arrive.

2. Multi-color banner catalog and rendering in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/banner.hpp`, `src/banner.cpp`, `src/view.cpp`, `libs/irc-tui/CMakeLists.txt`):
   - `struct StartupBanner { std::string_view name; std::vector<irc::core::BannerLine> lines; };`
   - `[[nodiscard]] std::size_t startupBannerCount();` (returns `8`).
   - `[[nodiscard]] StartupBanner startupBannerAt(std::size_t index);` (wraps modulo `startupBannerCount()`).
   - `[[nodiscard]] StartupBanner selectStartupBanner(std::uint64_t seed);` (deterministic selection for tests and reproducible seeding).
   - `[[nodiscard]] StartupBanner randomStartupBanner();` (uniform random selection using `std::random_device` + `std::mt19937_64`).
   - All 8 banners (`bitchx-chrome`, `inferno`, `synthwave`, `matrix-rain`, `ansi-blocks`, `toxic-acid`, `royal-gold`, `razor-crimson`) are pure 7-bit printable ASCII (`0x20..0x7E`), distinct, 8 to 11 lines tall, at most 74 columns wide, and use at least 3 distinct foreground `TextColor` values per banner.
   - `renderEntryRow` in `libs/irc-tui/src/view.cpp` renders `EntryKind::Banner` span-by-span with each span's `TextColor` and `bold` attribute (falling back to bold `theme.accent` when `spans` is empty) with no `"*** "` prefix.

3. Interactive launch wiring in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `src/client.cpp`, `src/main.cpp`):
   - Extend `ConnectConfig` with `std::vector<irc::core::BannerLine> startupBanner{};` (defaults to empty so existing tests stay untouched).
   - Add `void IrcClient::appendBannerLines(const std::vector<irc::core::BannerLine> &lines);` (works both when connected and when offline/stopped).
   - In `main.cpp` `runInteractive()`, select `const auto banner = irc::tui::randomStartupBanner();`:
     - If connecting to a host, pass `banner.lines` in `ConnectConfig::startupBanner`.
     - If launching offline (no host), call `client.appendBannerLines(banner.lines)`.

## Observable acceptance criteria

1. `irc::tui::startupBannerCount()` returns `8`, all 8 banners have unique names and distinct plain-text art, every line is pure printable 7-bit ASCII (`0x20..0x7E`) with width <= 74, every banner has at least 8 lines, and every banner uses at least 3 distinct foreground `TextColor` values.
2. `startupBannerAt` wraps modulo count cleanly and `selectStartupBanner(seed)` is deterministic while covering multiple distinct banners across seeds.
3. `formatEntry` formats `EntryKind::Banner` verbatim with no `"*** "` prefix, `renderToString` renders plain ASCII banner lines without `"*** "`, and `renderToAnsi` emits multiple distinct ANSI foreground color escapes across a banner's spans.
4. `Session::onConnected(bannerLines)` places colorful banner entries at the top of `status` before incoming server `001`/MOTD messages; `IrcClient::appendBannerLines` works when offline (stopped) and `ConnectConfig::startupBanner` populates `status` at the top when connecting against `FakeIrcServer`.
5. `libs/irc-core` remains pure with zero IO or thread headers; `libs/irc-tui` public headers leak zero `<ftxui/...>`; `libs/irc-proto`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
6. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/018-startup-banners.md`, `tests/startup_banners_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `irc/tui/banner.hpp` and `EntryKind::Banner`. Do not edit `tests/startup_banners_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/018-startup-banners.md`
- `libs/irc-core/include/irc/core/buffer.hpp`
- `libs/irc-core/src/buffer.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/CMakeLists.txt`
- `libs/irc-tui/include/irc/tui/banner.hpp`
- `libs/irc-tui/src/banner.cpp`
- `libs/irc-tui/src/view.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `apps/irc-app/src/main.cpp`
- `tests/CMakeLists.txt`
- `tests/startup_banners_test.cpp`

## Commit sequence

1. Commit `slices/018-startup-banners.md`, `tests/CMakeLists.txt`, and `tests/startup_banners_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/018-startup-banners` on branch `slice/018-startup-banners`.
