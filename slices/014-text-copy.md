# 014 Copy text from terminal screen and /copy command

## Goal

Enable native terminal mouse drag-to-select copy by disabling FTXUI mouse capture by default in `TerminalApp`, and add a `/copy [count]` slash command (with pure OSC 52 formatting in `libs/irc-tui` and native clipboard integration in `apps/irc-app`) so users can copy recent lines from the active window with either mouse selection or keyboard.

## Architecture and data shape

`libs/irc-core` owns `CopyCommand` parsing (`/copy` and `/copy <count>`) with zero IO. `libs/irc-tui` owns `TerminalOptions` (defaulting `trackMouse = false` so `ftxui::ScreenInteractive::Fullscreen()` does not hijack terminal mouse selection) and pure OSC 52 escape-sequence encoding (`formatOsc52Copy` using `irc::core::base64Encode`). `apps/irc-app` owns `formatRecentLinesForCopy()`, injectable `ClipboardWriter` handling inside `dispatchUiAction()`, and the default platform clipboard sink (macOS `pbcopy` via RAII pipe plus OSC 52 fallback) wired into `main.cpp`.

1. Command parser extension in `libs/irc-core` (`libs/irc-core/include/irc/core/command.hpp`, `src/command.cpp`, `src/session.cpp`):
   - Add `struct CopyCommand { std::size_t count = 1; bool operator==(const CopyCommand &) const = default; };` to `UserCommand`.
   - `/copy` parses as `CopyCommand{1}`; `/copy <N>` parses positive integer `N` in `1..1000`; invalid or zero counts return `InputError::MissingArgument`.
   - `Session::executeInput()` handles `CopyCommand` as a local no-op (`ActionResult{{}, false}`) so no IRC wire traffic is emitted.

2. Mouse capture disable and OSC 52 codec in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/clipboard.hpp`, `src/clipboard.cpp`, `include/irc/tui/terminal.hpp`, `src/terminal.cpp`, `libs/irc-tui/CMakeLists.txt`):
   - `[[nodiscard]] std::string formatOsc52Copy(std::string_view text)` returns `"\x1b]52;c;" + irc::core::base64Encode(text) + "\x07"` (or empty string when `text` is empty).
   - Add `struct TerminalOptions { bool trackMouse = false; bool operator==(const TerminalOptions &) const = default; };`.
   - Extend `TerminalApp` constructor with defaulted `TerminalOptions options = {}` and observer `[[nodiscard]] bool tracksMouse() const`.
   - In `TerminalApp::Impl::run()`, call `screen_.TrackMouse(options_.trackMouse)` before `screen_.Loop(component)` so terminal mouse drag selection and Cmd+C/Ctrl+Shift+C copy work natively by default.

3. Clipboard integration and `/copy` execution in `apps/irc-app` (`apps/irc-app/include/irc/app/cli.hpp`, `src/cli.cpp`, `src/main.cpp`):
   - `using ClipboardWriter = std::function<bool(std::string_view text)>;`
   - `[[nodiscard]] std::string joinRecentLines(const std::vector<std::string> &lines, std::size_t count)` joins the last `min(count, lines.size())` lines with `'\n'`.
   - `[[nodiscard]] bool copyToSystemClipboard(std::string_view text)` writes to macOS `pbcopy` (via RAII `FILE *` pipe) when on Apple platforms, or writes `irc::tui::formatOsc52Copy(text)` otherwise.
   - Extend `dispatchUiAction` with a defaulted clipboard writer parameter so tests never touch the host clipboard:
     `[[nodiscard]] bool dispatchUiAction(IrcClient &client, const irc::tui::UiAction &action, ClipboardWriter copyWriter = {});`
   - When `SubmitInput` parses as `CopyCommand`:
     - Collect recent lines from `client.bufferLines(client.activeWindow().target)`.
     - If empty, append local notice `"Nothing to copy in active window"`.
     - Otherwise invoke `copyWriter` (defaulting to `copyToSystemClipboard` when empty) and append `"Copied <N> line to clipboard"` / `"Copied <N> lines to clipboard"` (or `"Failed to copy to clipboard"` on writer failure).

## Observable acceptance criteria

1. `parseUserCommand` parses `/copy`, `/COPY`, and `/copy 5` into `CopyCommand`, and rejects `/copy 0`, `/copy -1`, and `/copy abc` with `InputError::MissingArgument`.
2. `irc::tui::formatOsc52Copy` returns `""` for empty input and exact `"\x1b]52;c;<base64>\x07"` for text.
3. `TerminalApp` defaults `tracksMouse()` to `false` (and respects `TerminalOptions{true}` when explicitly requested) without leaking `<ftxui/...>` into public headers.
4. `joinRecentLines` returns the last `min(count, lines.size())` lines joined by `'\n'`.
5. Against `FakeIrcServer`, `dispatchUiAction` with an injected `ClipboardWriter` executes `/copy` and `/copy 2` on `#jak`, delivers exact formatted lines to the writer without sending any IRC wire message, logs `"Copied 1 line to clipboard"` / `"Copied 2 lines to clipboard"`, and reports `"Nothing to copy in active window"` on an empty buffer.
6. `libs/irc-core` remains pure with zero IO or thread headers; `libs/irc-proto`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
7. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/014-text-copy.md`, `tests/text_copy_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `irc/tui/clipboard.hpp` and `CopyCommand`. Do not edit `tests/text_copy_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/014-text-copy.md`
- `libs/irc-core/include/irc/core/command.hpp`
- `libs/irc-core/src/command.cpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/CMakeLists.txt`
- `libs/irc-tui/include/irc/tui/clipboard.hpp`
- `libs/irc-tui/src/clipboard.cpp`
- `libs/irc-tui/include/irc/tui/terminal.hpp`
- `libs/irc-tui/src/terminal.cpp`
- `apps/irc-app/include/irc/app/cli.hpp`
- `apps/irc-app/src/cli.cpp`
- `apps/irc-app/src/main.cpp`
- `tests/CMakeLists.txt`
- `tests/text_copy_test.cpp`

## Commit sequence

1. Commit `slices/014-text-copy.md`, `tests/CMakeLists.txt`, and `tests/text_copy_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/014-text-copy` on branch `slice/014-text-copy`.
