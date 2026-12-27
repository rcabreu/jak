# 011 Interactive FTXUI terminal UI, CLI, and runnable irc-app

## Goal

Wire `apps/irc-app/src/main.cpp` into a live, usable BitchX-style interactive console IRC client with CLI flags (`--config`, `--host`, `--port`, `--tls`, `--nick`, `--join`, `--theme`, `--help`, `--version`), automatic channel join on `001`, real-time terminal redraws on incoming IRC events, input editing with history and Tab nick completion, and keyboard navigation (`PageUp`/`PageDown` scrollback, `Ctrl+N`/`Ctrl+P` and `Alt+1..9` window switching, `Ctrl+C` and `/quit` clean exit).

## Architecture and data shape

`libs/irc-tui` owns the pure `InputController` (line editing, cursor movement, history, Tab nick completion, and key-to-action mapping with zero FTXUI headers) plus `TerminalApp` (wrapping `ftxui::ScreenInteractive::Fullscreen()` behind a Pimpl boundary so `<ftxui/...>` stays hidden from public headers). `apps/irc-app` owns CLI argument parsing and TOML merge (`cli.{hpp,cpp}`), `IrcClient` auto-join on `001` and `setOnUpdate` callback notifications, `dispatchUiAction` glue, and the runnable `main.cpp` entrypoint while preserving non-TTY / `--version` smoke output (`"jak"`).

1. Pure input controller in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/controller.hpp`, `libs/irc-tui/src/controller.cpp`, `libs/irc-tui/CMakeLists.txt`):
   - `enum class KeyKind { Character, Backspace, Delete, Left, Right, Home, End, Up, Down, Enter, PageUp, PageDown, CtrlN, CtrlP, CtrlC, AltNumber, Tab };`
   - `struct KeyEvent { KeyKind kind; char character = '\0'; std::size_t number = 0; bool operator==(const KeyEvent &) const = default; };`
   - `enum class UiActionKind { None, SubmitInput, ScrollUp, ScrollDown, ScrollToBottom, SelectWindow, NextWindow, PrevWindow, Quit };`
   - `struct UiAction { UiActionKind kind = UiActionKind::None; std::string text; std::size_t amount = 0; bool operator==(const UiAction &) const = default; };`
   - `class InputController`:
     - `[[nodiscard]] UiAction handleKey(const KeyEvent &event, const std::vector<std::string> &nicks = {})`.
     - `[[nodiscard]] const std::string &inputText() const` and `[[nodiscard]] std::size_t cursorPos() const`.
     - Supports insert at cursor, `Backspace`, `Delete`, `Left`/`Right`/`Home`/`End`, command history (`Up`/`Down` preserving current draft), `Enter` submit (pushing non-empty lines to history), `PageUp`/`PageDown` (10 lines), `CtrlN`/`CtrlP`, `AltNumber`, `CtrlC`, and `Tab` nick completion (stripping `@`/`+`, appending `": "` at start of line or `" "` mid-line).

2. Live FTXUI terminal runner in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/terminal.hpp`, `libs/irc-tui/src/terminal.cpp`, `libs/irc-tui/src/view.cpp`, `libs/irc-tui/CMakeLists.txt`):
   - Link `ftxui::component` privately to `irc-tui`; keep `<ftxui/...>` out of `terminal.hpp` and `controller.hpp`.
   - `struct TerminalHooks { std::function<ViewState(std::string_view inputText, std::size_t cursorPos)> snapshotState; std::function<bool(const UiAction &action)> onAction; };`
   - `class TerminalApp` (Pimpl via `std::unique_ptr<Impl>`):
     - `explicit TerminalApp(TerminalHooks hooks);`
     - `void run();` (runs `ftxui::ScreenInteractive::Fullscreen()`, renders live terminal dimensions using the shared BitchX layout, translates FTXUI events to `KeyEvent`, feeds `InputController`, and calls `onAction`).
     - `void requestRedraw();` (thread-safe via `PostEvent(ftxui::Event::Custom)`).
     - `void requestExit();` (thread-safe via `ExitLoopClosure()`).

3. Client auto-join and update callback in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `apps/irc-app/src/client.cpp`):
   - Extend `ConnectConfig` with default-initialized `std::vector<std::string> autoJoin{};`.
   - When `Session` transitions to `ConnectionState::Registered` on `001`, automatically enqueue `JOIN` for each channel in `autoJoin_` once per connection.
   - Add `void setOnUpdate(std::function<void()> callback)` invoked outside `mutex_` whenever `publishSnapshot()` runs.

4. CLI parser, action dispatcher, and runnable entrypoint in `apps/irc-app` (`apps/irc-app/include/irc/app/cli.hpp`, `apps/irc-app/src/cli.cpp`, `apps/irc-app/src/main.cpp`, `apps/irc-app/CMakeLists.txt`):
   - `struct CliOptions` covering `--help`/`-h`, `--version`/`-v`, `--config`/`-c`, `--host`/`-s`, `--port`/`-p`, `--tls`, `--no-verify-tls`, `--ca-cert-file`, `--server-name`, `--nick`/`-n`, `--user`, `--real-name`, `--sasl-user`, `--sasl-pass`, repeatable `--join`/`-j`, `--theme`, and `--scrollback`.
   - `struct CliError { std::string message; bool operator==(const CliError &) const = default; };`
   - `[[nodiscard]] std::expected<CliOptions, CliError> parseCliArgs(std::span<const std::string_view> args);`
   - `[[nodiscard]] std::expected<AppConfig, CliError> resolveAppConfig(const CliOptions &options);`
   - `[[nodiscard]] std::string cliUsageText();`
   - `[[nodiscard]] bool dispatchUiAction(IrcClient &client, const irc::tui::UiAction &action);` (routes `SubmitInput`, `ScrollUp`, `ScrollDown`, `ScrollToBottom`, `SelectWindow`, `NextWindow`, `PrevWindow`, and `Quit`; returns `true` when the UI loop should exit).
   - `apps/irc-app/src/main.cpp`:
     - Handles `--version` and `--help`.
     - Prints `"jak (irc-proto, irc-core, irc-tui)\n"` and exits 0 when run with no `--config`/`--host` on a non-TTY stdin (preserving `irc_app_smoke`).
     - Connects `IrcClient` when a host is configured, wires `setOnUpdate` to `TerminalApp::requestRedraw`, runs `TerminalApp::run()`, and disconnects cleanly on exit.

## Observable acceptance criteria

1. `InputController` edits text at cursor, navigates command history while preserving drafts, completes nicks on `Tab` (`@`/`+` stripped, `": "` at line start, `" "` mid-line), and maps `Enter`, `PageUp`, `PageDown`, `CtrlN`, `CtrlP`, `AltNumber`, and `CtrlC` to exact `UiAction` values.
2. `parseCliArgs` and `resolveAppConfig` parse all CLI flags, merge CLI overrides onto a TOML config file, default `user`/`realName` to `nick` and port to `6697` under `--tls`, and reject unknown flags, missing arguments, invalid ports, invalid themes, and missing config files with typed `CliError`.
3. Against `FakeIrcServer`, `IrcClient` auto-joins configured `autoJoin` channels upon `001`, invokes `setOnUpdate` on incoming updates, and `dispatchUiAction` drives window switching, scrollback, `/me`/`PRIVMSG`, and clean `/quit` exit.
4. `irc-app` invoked with no arguments on non-TTY stdin prints `"jak"` and exits 0 (`irc_app_smoke` green).
5. `libs/irc-proto` and `libs/irc-core` remain untouched and pure; `libs/irc-tui/include/irc/tui/{controller,terminal,theme,view}.hpp` hide `<ftxui/...>`; `apps/irc-app/include/irc/app/{cli,client,config}.hpp` hide `<asio.hpp>`, `<openssl/...>`, and `<toml++/toml.hpp>`.
6. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/BACKLOG.md`, `slices/011-interactive-app.md`, `tests/interactive_app_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `irc/tui/controller.hpp` and `irc/app/cli.hpp`. Do not edit `tests/interactive_app_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/BACKLOG.md`
- `slices/011-interactive-app.md`
- `libs/irc-tui/CMakeLists.txt`
- `libs/irc-tui/include/irc/tui/controller.hpp`
- `libs/irc-tui/src/controller.cpp`
- `libs/irc-tui/include/irc/tui/terminal.hpp`
- `libs/irc-tui/src/terminal.cpp`
- `libs/irc-tui/src/view.cpp`
- `apps/irc-app/CMakeLists.txt`
- `apps/irc-app/include/irc/app/cli.hpp`
- `apps/irc-app/src/cli.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `apps/irc-app/src/config.cpp`
- `apps/irc-app/src/main.cpp`
- `tests/CMakeLists.txt`
- `tests/interactive_app_test.cpp`

## Commit sequence

1. Commit `slices/BACKLOG.md`, `slices/011-interactive-app.md`, `tests/CMakeLists.txt`, and `tests/interactive_app_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-tui` and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/011-interactive-app` on branch `slice/011-interactive-app`.
