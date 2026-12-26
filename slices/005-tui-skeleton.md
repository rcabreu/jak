# 005 FTXUI TUI skeleton with BitchX look and feel

## Goal

Build the pure FTXUI rendering layer in `libs/irc-tui` with a BitchX-style three-band layout (main message window, royal-blue status bar, and bottom input prompt), verified by deterministic render-to-string snapshot tests.

## Architecture and data shape

Following `AGENTS.md`, `libs/irc-tui` paints state only and never owns network IO, threads, wall-clock reads, or protocol decisions. It links `PUBLIC irc-core` and `PRIVATE ftxui::dom ftxui::screen jak_options`, keeping `<ftxui/...>` private to `src/view.cpp`.

Add `"ftxui"` to `vcpkg.json` (version 7.0.3 in the local vcpkg ports tree).

Public header `libs/irc-tui/include/irc/tui/view.hpp` in namespace `irc::tui`:

- `ViewState` struct:
  - `std::string clockText` (caller-supplied `"HH:MM"` string for deterministic rendering)
  - `std::string nick` (active nickname, defaults to `""`)
  - `std::size_t windowNumber = 1`
  - `std::string activeTarget` (channel or buffer name such as `"#jak"` or `"status"`)
  - `std::string serverName` (connected server hostname, empty when offline)
  - `irc::core::ConnectionState connectionState = irc::core::ConnectionState::Disconnected`
  - `std::vector<irc::core::BufferEntry> entries` (entries for the active buffer in chronological order)
  - `std::string inputText` (current text in the input line)
- `ViewportSize` struct:
  - `int width = 80`
  - `int height = 24`
- `[[nodiscard]] std::string renderToString(const ViewState &state, ViewportSize viewport)`:
  - Renders `state` through FTXUI onto an `ftxui::Screen` of `(width, height)` cells and returns plain UTF-8 lines separated by `\n` (exactly `height` lines of `width` characters, no ANSI escape codes).
  - Returns `""` when `viewport.width <= 0` or `viewport.height <= 0`.
- `[[nodiscard]] std::string renderToAnsi(const ViewState &state, ViewportSize viewport)`:
  - Renders `state` through FTXUI onto an `ftxui::Screen` of `(width, height)` cells and returns the ANSI-styled terminal output from `screen.ToString()`.
  - Returns `""` when `viewport.width <= 0` or `viewport.height <= 0`.

## BitchX layout specification

Three stacked bands with zero decorative box borders:

1. Main message window (top `max(0, height - 2)` rows, black background):
   - Displays the latest `entries` that fit in the pane height (tailing the bottom so the newest message sits directly above the status bar; older entries scroll off the top when `entries.size() > paneHeight`).
   - Empty rows above the first visible entry remain blank space so messages anchor cleanly above the status line.
   - Styling per `irc::core::EntryKind`:
     - `EntryKind::Message`: cyan `<` + bold white `sender` + cyan `>` + default/white `text` (`<bob> hello world`).
     - `EntryKind::Join`: cyan `***` + bold cyan `sender` + gray `has joined` + bold white `text` (`*** alice has joined #jak`).
     - `EntryKind::System`: cyan `***` + gray `text` (`*** Welcome to FakeIRC`).
   - Long lines clip cleanly to `viewport.width` without overflowing onto adjacent rows.

2. Status bar (row `height - 2`, full-width royal blue `Color::Blue` background):
   - Classic BitchX bracketed segments:
     `[<clock>] [<nick>] [<window>:<target>] [<server>] [<state>]`
   - Fallbacks when fields are empty: `clockText` -> `"--:--"`, `nick` -> `"none"`, `activeTarget` -> `"status"`, `serverName` -> `"offline"`.
   - `ConnectionState` labels: `Disconnected` -> `"disconnected"`, `Connecting` -> `"connecting"`, `Registering` -> `"registering"`, `Registered` -> `"registered"`.
   - Brackets render in bright cyan (`Color::CyanLight`) and values render in bold white (`Color::White`) on the full-width blue bar.

3. Input bar (row `height - 1`, black background):
   - Classic BitchX prompt: `[<target>] <inputText>` where `<target>` defaults to `"status"` when `activeTarget` is empty.
   - Brackets render in bright cyan, `<target>` in bold white, and `<inputText>` in default white.

Example 80x8 plain snapshot (`renderToString`):

```text
                                                                                
                                                                                
*** Welcome to Libera.Chat                                                      
*** alice has joined #jak                                                       
<bob> hey alice, jak's new BitchX TUI is coming together!                       
<carol> classic royal blue status bar + clean prompt                            
[17:20] [alice] [1:#jak] [irc.libera.chat] [registered]                         
[#jak] /msg bob looks great                                                     
```

## Observable acceptance criteria

1. `renderToString` produces an exact full-frame golden snapshot on a fixed viewport (`80x8`) showing blank top rows, `System`/`Join`/`Message` entries anchored above row `height - 2`, the BitchX status line on row `height - 2`, and the `[#jak] <input>` prompt on row `height - 1`.
2. When `entries.size()` exceeds `height - 2`, `renderToString` displays only the most recent `height - 2` entries in order, dropping older entries off the top while keeping the status bar and input line pinned to the bottom two rows.
3. Empty state defaults render `[--:--] [none] [1:status] [offline] [disconnected]` on the status bar and `[status] ` on the input bar.
4. All four `ConnectionState` values (`Disconnected`, `Connecting`, `Registering`, `Registered`) render their exact lowercase status labels.
5. Long messages, long status lines, and small viewports (`width = 20`, `height = 2`, `height = 1`, `width = 0`, `height = 0`) never crash, never overflow row count or column width, and pass under ASan and UBSan.
6. `renderToAnsi` emits real ANSI color escape sequences (`\x1b[`) for the royal-blue status bar and colored message/prompt styling, while `renderToString` contains zero `\x1b` escape bytes.
7. `libs/irc-tui/include/irc/tui/view.hpp` does not expose `<ftxui/...>` headers, and `libs/irc-tui` links only `PUBLIC irc-core` and `PRIVATE ftxui::dom ftxui::screen jak_options` with no IO or network calls.
8. `libs/irc-proto`, `libs/irc-core`, and `apps/irc-app` remain untouched.
9. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/005-tui-skeleton.md`, `vcpkg.json` (adding `ftxui`), `tests/CMakeLists.txt`, and `tests/tui_skeleton_test.cpp` before implementing `view.{hpp,cpp}` so the build fails on the missing implementation. Do not edit `tests/tui_skeleton_test.cpp` during implementation without human approval.

`tests/tui_skeleton_test.cpp` contains deterministic render-to-string golden snapshot tests, overflow/tailing tests, default and connection-state label tests, small/degenerate viewport tests, and ANSI-styling presence tests.

## Files this slice may touch

- `slices/005-tui-skeleton.md`
- `vcpkg.json`
- `libs/irc-tui/CMakeLists.txt`
- `libs/irc-tui/include/irc/tui/view.hpp`
- `libs/irc-tui/src/view.cpp`
- `tests/CMakeLists.txt`
- `tests/tui_skeleton_test.cpp`

Files this slice must not edit:

- `scripts/verify.sh`
- `AGENTS.md`
- `loop/LOOP.md`
- `libs/irc-proto/*`
- `libs/irc-core/*`
- `apps/irc-app/*`
- `tests/hello_test.cpp`
- `tests/parser_test.cpp`
- `tests/fake_server_test.cpp`
- `tests/connect_test.cpp`
- `tests/join_privmsg_test.cpp`
- `tests/support/*`

## Commit sequence

1. Commit `slices/005-tui-skeleton.md`, `vcpkg.json`, `tests/CMakeLists.txt`, and `tests/tui_skeleton_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-tui/CMakeLists.txt`, `libs/irc-tui/include/irc/tui/view.hpp`, and `libs/irc-tui/src/view.cpp`.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/005-tui-skeleton` on branch `slice/005-tui-skeleton`.
