# 009 TOML config, BitchX themes, and scrollback

## Goal

Add TOML configuration loading via `toml++` in `apps/irc-app`, add named BitchX color themes and custom color overrides in `libs/irc-tui`, and add bounded scrollback buffers plus per-window scrollback navigation in `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app`.

## Architecture and data shape

`libs/irc-core` owns bounded `TextBuffer` capacity and per-window scrollback offsets with zero IO and zero TOML headers. `libs/irc-tui` owns the `ThemeColor` enum, `Theme` struct, built-in themes (`bitchx`, `matrix`, `amber`), color name parser, and scrollback viewport rendering while keeping `<ftxui/...>` out of public headers and preserving byte-for-byte identical output for default `ViewState`. `apps/irc-app` owns TOML parsing and validation via `tomlplusplus` behind `config.hpp` (hiding `<toml++/toml.hpp>`) and wires configured theme, scrollback limit, and scroll navigation into `IrcClient`.

1. Dependencies and build wiring (`vcpkg.json`, `libs/irc-tui/CMakeLists.txt`, `apps/irc-app/CMakeLists.txt`, `tests/CMakeLists.txt`):
   - Add `"tomlplusplus"` to `vcpkg.json`.
   - Add `src/theme.cpp` to `irc-tui`.
   - Find `tomlplusplus` and link `tomlplusplus::tomlplusplus` privately to `irc-app-lib`; add `src/config.cpp` to `irc-app-lib`.

2. Bounded scrollback and scroll navigation in `libs/irc-core` (`libs/irc-core/include/irc/core/buffer.hpp`, `src/buffer.cpp`, `include/irc/core/session.hpp`, `src/session.cpp`):
   - `TextBuffer`:
     - Add `static constexpr std::size_t defaultMaxEntries = 1000;`.
     - Add `explicit TextBuffer(std::size_t maxEntries = defaultMaxEntries);`.
     - `append(BufferEntry)` evicts oldest entries from the front whenever `maxEntries_ > 0` and size exceeds `maxEntries_`.
     - Add `[[nodiscard]] std::size_t maxEntries() const` and `void setMaxEntries(std::size_t maxEntries)` (trimming oldest entries if current size exceeds the new limit).
   - `WindowInfo`:
     - Add default-initialized `std::size_t scrollOffset = 0;`.
   - `Session`:
     - Extend constructor with a defaulted scrollback limit:
       `explicit Session(Identity identity, std::optional<SaslCredentials> sasl = std::nullopt, std::size_t scrollbackLimit = TextBuffer::defaultMaxEntries);`
     - Newly created buffers use `scrollbackLimit_`.
     - Add `[[nodiscard]] std::size_t scrollbackLimit() const`.
     - Add `void scrollUp(std::size_t lines)`, `void scrollDown(std::size_t lines)`, and `void scrollToBottom()` operating on the active window's `scrollOffset` (`scrollUp` clamps to the active window buffer's entry count; `scrollDown` saturates at `0`).
     - Per-window `scrollOffset` is preserved independently when switching windows.

3. BitchX themes and scrollback rendering in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/theme.hpp`, `src/theme.cpp`, `include/irc/tui/view.hpp`, `src/view.cpp`):
   - `enum class ThemeColor` (`Black`, `Red`, `Green`, `Yellow`, `Blue`, `Magenta`, `Cyan`, `GrayLight`, `GrayDark`, `RedLight`, `GreenLight`, `YellowLight`, `BlueLight`, `MagentaLight`, `CyanLight`, `White`).
   - `struct Theme` with `name`, `background`, `text`, `systemText`, `accent`, `sender`, `barBackground`, `barAccent`, `barText`, `inputBackground`, `inputAccent`, `inputText`, and defaulted `operator==`.
   - `[[nodiscard]] Theme defaultBitchxTheme()` matching the exact slice 005/007 BitchX palette.
   - `[[nodiscard]] std::optional<Theme> themeByName(std::string_view name)` supporting `"bitchx"`, `"matrix"`, and `"amber"` (ASCII case-insensitive).
   - `[[nodiscard]] std::optional<ThemeColor> parseThemeColor(std::string_view name)` parsing snake_case color names case-insensitively (such as `"blue"`, `"cyan_light"`, `"gray_dark"`, `"yellow_light"`).
   - Extend `ViewState` with default-initialized fields:
     - `std::size_t scrollOffset = 0;`
     - `Theme theme = defaultBitchxTheme();`
   - Message pane rendering applies `clampedOffset = min(scrollOffset, entries.size() - shownCount)` so `scrollOffset == 0` tails the newest entries unchanged and `scrollOffset > 0` shifts the window upward without exposing blank lines past the first entry.
   - Status bar appends `[+<clampedOffset>]` when `clampedOffset > 0` and stays unchanged when `clampedOffset == 0`.
   - All bars and message rows use `state.theme` colors so switching themes changes ANSI styling while keeping plain text identical.

4. TOML configuration loader in `apps/irc-app` (`apps/irc-app/include/irc/app/config.hpp`, `src/config.cpp`):
   - `enum class ConfigError { FileNotFound, ParseError, InvalidValue };`
   - `struct ConfigDiagnostic { ConfigError error; std::string message; bool operator==(const ConfigDiagnostic &) const = default; };`
   - `struct AppConfig { ConnectConfig connection; std::vector<std::string> autoJoin; std::size_t scrollbackLimit = irc::core::TextBuffer::defaultMaxEntries; irc::tui::Theme theme = irc::tui::defaultBitchxTheme(); };`
   - `[[nodiscard]] std::expected<AppConfig, ConfigDiagnostic> parseConfigToml(std::string_view tomlText);`
   - `[[nodiscard]] std::expected<AppConfig, ConfigDiagnostic> loadConfigFile(const std::filesystem::path &path);`
   - Supports `[server]` (`host`, `port`, `auto_join`), `[identity]` (`nick`, `user`, `real_name`), `[tls]` (`enabled`, `verify_peer`, `ca_cert_file`, `ca_cert_pem`, `server_name`), `[sasl]` (`username`, `password`, `authzid`), `[ui]` (`theme`, `scrollback`), and `[ui.colors]` per-slot overrides.
   - Defaults `server.port` to `6697` when `tls.enabled` is true and port is omitted, or `6667` otherwise. Rejects invalid ports, zero/negative/excessive scrollback (`< 1` or `> 100000`), unknown themes, unknown color keys or names, malformed TOML, and missing files.

5. Client integration in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `src/client.cpp`):
   - Extend `ConnectConfig` with default-initialized `std::size_t scrollbackLimit = irc::core::TextBuffer::defaultMaxEntries;` and `irc::tui::Theme theme = irc::tui::defaultBitchxTheme();`.
   - Add `void scrollUp(std::size_t lines)`, `void scrollDown(std::size_t lines)`, `void scrollToBottom()`, and `void setTheme(irc::tui::Theme theme)` on `IrcClient`.
   - Pass `config.scrollbackLimit` into `Session`, store `theme_` under `mutex_`, and project `activeWindow_.scrollOffset` and `theme_` into `IrcClient::viewState()`.

## Observable acceptance criteria

1. `TextBuffer` caps stored entries to `maxEntries` (FIFO eviction) and trims cleanly on `setMaxEntries`; `Session` applies `scrollbackLimit` to channel buffers and maintains independent clamped per-window `scrollOffset` via `scrollUp`, `scrollDown`, and `scrollToBottom`.
2. `themeByName` resolves `"bitchx"`, `"matrix"`, and `"amber"` case-insensitively, `parseThemeColor` resolves all 16 `ThemeColor` values, `renderToAnsi` emits distinct styling for different themes while `renderToString` matches, and scrolled viewports display older history with a clamped `[+N]` status indicator while leaving all slice 005/007 snapshots unchanged when `scrollOffset == 0`.
3. `parseConfigToml` and `loadConfigFile` parse full and minimal TOML configs, apply `[ui.colors]` overrides on top of named themes, default TLS ports to `6697`, and return typed `FileNotFound`, `ParseError`, and `InvalidValue` diagnostics on bad inputs.
4. End to end against `FakeIrcServer`, `IrcClient` connects using a parsed `AppConfig` (`theme = "amber"`, `scrollback = 4`, `auto_join = ["#jak"]`), enforces the 4-entry scrollback cap, renders the `"amber"` theme in `viewState()`, and shifts visible history with `scrollUp` and `scrollToBottom`.
5. `libs/irc-core` remains pure with zero IO, TOML, or thread headers; `libs/irc-tui/include/irc/tui/{theme,view}.hpp` hide `<ftxui/...>`; `apps/irc-app/include/irc/app/config.hpp` hides `<toml++/toml.hpp>`.
6. `libs/irc-proto`, `apps/irc-app/src/main.cpp`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
7. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/009-config-themes.md`, `tests/config_themes_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on the missing `irc/tui/theme.hpp` and `irc/app/config.hpp`. Do not edit `tests/config_themes_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/009-config-themes.md`
- `vcpkg.json`
- `libs/irc-core/include/irc/core/buffer.hpp`
- `libs/irc-core/src/buffer.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/CMakeLists.txt`
- `libs/irc-tui/include/irc/tui/theme.hpp`
- `libs/irc-tui/src/theme.cpp`
- `libs/irc-tui/include/irc/tui/view.hpp`
- `libs/irc-tui/src/view.cpp`
- `apps/irc-app/CMakeLists.txt`
- `apps/irc-app/include/irc/app/config.hpp`
- `apps/irc-app/src/config.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/config_themes_test.cpp`

## Commit sequence

1. Commit `slices/009-config-themes.md`, `tests/CMakeLists.txt`, and `tests/config_themes_test.cpp` first so acceptance tests fail before implementation.
2. Commit `vcpkg.json`, `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/009-config-themes` on branch `slice/009-config-themes`.
