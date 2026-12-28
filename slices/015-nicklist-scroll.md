# 015 Scrollable channel user list

## Goal

Allow users to scroll the channel user list sidebar independently of the channel message feed, with per-window nicklist offsets in `libs/irc-core`, clamped nicklist viewport rendering with overflow indicators in `libs/irc-tui`, and `Ctrl+U` / `Ctrl+D` keybindings wired through `apps/irc-app`.

## Architecture and data shape

`libs/irc-core` owns per-window `nicklistOffset` state and pure scrolling methods on `Session` with zero IO or viewport coupling. `libs/irc-tui` owns `ViewState::nicklistOffset`, clamped nicklist windowing with `^` / `v` overflow indicators in `renderNicklistPane`, `KeyKind::CtrlU` / `KeyKind::CtrlD` mapping to `UiActionKind::ScrollNicklistUp` / `UiActionKind::ScrollNicklistDown` in `InputController`, and FTXUI event translation in `TerminalApp`. `apps/irc-app` forwards nicklist scroll actions through `IrcClient` and `dispatchUiAction` and documents the keybindings in `cliUsageText()`.

1. Per-window nicklist scroll state in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `src/session.cpp`):
   - Extend `WindowInfo` and `Session::WindowSlot` with `std::size_t nicklistOffset = 0;`.
   - Add `void scrollNicklistUp(std::size_t lines);`, `void scrollNicklistDown(std::size_t lines);`, and `void resetNicklistScroll();` to `Session`.
   - `scrollNicklistDown` advances `nicklistOffset` toward the end of the active channel's member list, clamped to `memberCount > 0 ? memberCount - 1 : 0` (and `0` on non-channel windows such as `status` or queries).
   - `scrollNicklistUp` clamps the current offset against the current member count before subtracting `lines` toward `0`, so shrinking channels remain responsive.
   - `nicklistOffset` persists independently per window when switching windows.

2. Clamped nicklist viewport and keybindings in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/view.hpp`, `src/view.cpp`, `include/irc/tui/controller.hpp`, `src/controller.cpp`, `src/terminal.cpp`):
   - Extend `ViewState` with `std::size_t nicklistOffset = 0;`.
   - Clamp `state.nicklistOffset` to `nicks.size() > paneHeight ? nicks.size() - paneHeight : 0` in `renderNicklistPane`.
   - Render rows starting at the clamped offset, showing `^` at the right edge of the first nicklist row when users exist above the visible window and `v` at the right edge of the last nicklist row when users exist below.
   - Add `KeyKind::CtrlU`, `KeyKind::CtrlD`, `UiActionKind::ScrollNicklistUp`, `UiActionKind::ScrollNicklistDown`, and `InputController::defaultNicklistScrollStep = 5`.
   - Translate `ftxui::Event::CtrlU` and `ftxui::Event::CtrlD` in `TerminalApp`.

3. Client forwarding and CLI help in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `src/client.cpp`, `src/cli.cpp`):
   - Add `scrollNicklistUp`, `scrollNicklistDown`, and `resetNicklistScroll` to `IrcClient` via the existing `dispatchScroll` helper.
   - Populate `ViewState::nicklistOffset` from `activeWindow_.nicklistOffset` in `IrcClient::viewState`.
   - Handle `ScrollNicklistUp` and `ScrollNicklistDown` in `dispatchUiAction` and document `Ctrl+U / Ctrl+D` in `cliUsageText()`.

## Observable acceptance criteria

1. `Session` tracks `nicklistOffset` per window, clamps `scrollNicklistDown` to `memberCount - 1` (and `0` on non-channel windows), clamps `scrollNicklistUp` cleanly after members leave, and resets to `0` via `resetNicklistScroll`.
2. `renderToString` displays the clamped slice of `ViewState::nicks` starting at `nicklistOffset`, renders `^` on row 0 when hidden nicks exist above and `v` on the last visible nicklist row when hidden nicks exist below, and renders neither indicator when all nicks fit.
3. `InputController` maps `KeyKind::CtrlU` to `UiActionKind::ScrollNicklistUp` and `KeyKind::CtrlD` to `UiActionKind::ScrollNicklistDown` with step `defaultNicklistScrollStep` without mutating input text.
4. Against `FakeIrcServer`, `IrcClient` and `dispatchUiAction` scroll `#jak`'s user list down, up, and back to top, updating `activeWindow().nicklistOffset`, `viewState().nicklistOffset`, and the rendered frame; `cliUsageText()` documents `Ctrl+U` and `Ctrl+D`.
5. `libs/irc-core` remains pure with zero IO or thread headers; `libs/irc-tui` public headers leak zero `<ftxui/...>`; `libs/irc-proto`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
6. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/015-nicklist-scroll.md`, `tests/nicklist_scroll_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `nicklistOffset`, `scrollNicklistDown`, and `KeyKind::CtrlU`/`CtrlD`. Do not edit `tests/nicklist_scroll_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/015-nicklist-scroll.md`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/include/irc/tui/view.hpp`
- `libs/irc-tui/src/view.cpp`
- `libs/irc-tui/include/irc/tui/controller.hpp`
- `libs/irc-tui/src/controller.cpp`
- `libs/irc-tui/src/terminal.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `apps/irc-app/src/cli.cpp`
- `tests/CMakeLists.txt`
- `tests/nicklist_scroll_test.cpp`

## Commit sequence

1. Commit `slices/015-nicklist-scroll.md`, `tests/CMakeLists.txt`, and `tests/nicklist_scroll_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/015-nicklist-scroll` on branch `slice/015-nicklist-scroll`.
