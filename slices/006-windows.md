# 006 Multiple windows and slash commands

## Goal

Add multi-window management (`status`, channels, and direct-message queries) and slash command handling (`/window`, `/join`, `/part`, `/msg`, `/quit`, plus plain-text chat input) in pure `libs/irc-core`, wired through `apps/irc-app` and bridged to `irc::tui::ViewState`.

## Architecture and data shape

`libs/irc-core` owns slash-command parsing, window state, and `PART`/`QUIT` protocol transitions with zero IO. `apps/irc-app` executes user input on the `io_context` thread, flushes `QUIT` before closing the socket, and builds `irc::tui::ViewState` snapshots for rendering.

1. Pure command parser in `libs/irc-core` (`libs/irc-core/include/irc/core/command.hpp`, `libs/irc-core/src/command.cpp`) in namespace `irc::core`:
   - `SayCommand { std::string text; }`
   - `JoinCommand { std::string channel; }`
   - `PartCommand { std::optional<std::string> channel; std::optional<std::string> reason; }`
   - `MsgCommand { std::string target; std::string text; }`
   - `WindowCommand { std::string selector; }`
   - `QuitCommand { std::optional<std::string> reason; }`
   - `using UserCommand = std::variant<SayCommand, JoinCommand, PartCommand, MsgCommand, WindowCommand, QuitCommand>;`
   - `enum class InputError { EmptyInput, UnknownCommand, MissingArgument };`
   - `[[nodiscard]] std::expected<UserCommand, InputError> parseUserCommand(std::string_view input)`:
     - Rejects empty or space-only input with `InputError::EmptyInput`.
     - Non-`/` input returns `SayCommand{std::string(input)}`.
     - Matches slash command names ASCII case-insensitively:
       - `/join <channel>` returns `JoinCommand`.
       - `/part` returns `PartCommand{nullopt, nullopt}`; `/part <#chan|&chan> [reason]` sets `channel` and optional `reason`; `/part <reason>` sets `channel = nullopt` and `reason`.
       - `/msg <target> <text>` returns `MsgCommand` (preserving spaces in `<text>`).
       - `/window <selector>` and alias `/win <selector>` return `WindowCommand`.
       - `/quit [reason]` returns `QuitCommand`.
       - Missing required arguments return `InputError::MissingArgument`; unknown `/commands` return `InputError::UnknownCommand`.

2. Multi-window state and actions in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `libs/irc-core/src/session.cpp`) in namespace `irc::core`:
   - `struct WindowInfo { std::size_t number = 1; std::string target; bool hasActivity = false; bool operator==(const WindowInfo &) const = default; };`
   - `struct ActionResult { std::vector<irc::proto::Message> outbound; bool quitRequested = false; bool operator==(const ActionResult &) const = default; };`
   - `enum class ActionError { EmptyInput, UnknownCommand, MissingArgument, NotRegistered, InvalidChannel, NotInChannel, InvalidTarget, InvalidText, WindowNotFound, CannotSendToStatus };`
   - Add `NotInChannel` to `CommandError`.
   - Window invariants on `Session`:
     - Window 1 is always `"status"` (initialized in constructor and reset in `onConnected()`).
     - Self `JOIN` echo opens a window for the channel (if absent) and activates it.
     - Direct `PRIVMSG` from another nick opens a query window for that nick (if absent) without stealing focus and marks `hasActivity = true` while inactive.
     - Channel `PRIVMSG` for an inactive window marks `hasActivity = true`.
     - Outbound `/msg <target> <text>` opens a query window for non-channel `<target>` if absent.
     - Inbound `PART` appends `*** <sender> has left <channel>` (or `*** <sender> has left <channel> (<reason>)`) to the channel buffer. On self `PART`, removes the channel from joined channels and removes its window, renumbering remaining windows `1..N` and keeping the active window valid (falling back to Window 1 `"status"` if the parted window was active).
   - New methods on `Session`:
     - `[[nodiscard]] std::vector<WindowInfo> windows() const` returns 1-based windows in order.
     - `[[nodiscard]] WindowInfo activeWindow() const` returns the currently active window.
     - `[[nodiscard]] std::expected<void, ActionError> selectWindow(std::string_view selector)` selects by 1-based positive integer, `"next"`, `"prev"`, or target name (ASCII case-insensitive), clearing `hasActivity` on the selected window; returns `ActionError::WindowNotFound` on invalid selector.
     - `[[nodiscard]] std::expected<irc::proto::Message, CommandError> part(std::string_view channel, std::optional<std::string_view> reason = std::nullopt) const` validates `Registered`, valid channel, joined membership (`NotInChannel`), and reason control chars (`InvalidText`).
     - `[[nodiscard]] std::expected<irc::proto::Message, CommandError> quit(std::optional<std::string_view> reason = std::nullopt) const` validates active state (`Registering` or `Registered`) and reason control chars (`InvalidText`).
     - `[[nodiscard]] std::expected<ActionResult, ActionError> executeInput(std::string_view input)` parses via `parseUserCommand` and executes `SayCommand` (rejecting `"status"` with `CannotSendToStatus`), `JoinCommand`, `PartCommand`, `MsgCommand`, `WindowCommand`, or `QuitCommand`.

3. Client extensions in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `apps/irc-app/src/client.cpp`) in namespace `irc::app`:
   - `[[nodiscard]] std::expected<void, irc::core::ActionError> executeInput(std::string_view input)` dispatches `Session::executeInput` on `ioContext_`, enqueues outbound messages, updates published snapshots, and when `quitRequested` is `true` closes the socket only after the queued `QUIT` line finishes writing.
   - `[[nodiscard]] std::vector<irc::core::WindowInfo> windows() const` returns a thread-safe snapshot of windows.
   - `[[nodiscard]] irc::core::WindowInfo activeWindow() const` returns a thread-safe snapshot of the active window.
   - `[[nodiscard]] irc::tui::ViewState viewState(std::string_view clockText, std::string_view inputText = "") const` builds an `irc::tui::ViewState` from the active window and current connection snapshot for direct rendering with `irc::tui::renderToString`.
   - `[[nodiscard]] bool waitForActiveTarget(std::string_view target, std::chrono::milliseconds timeout) const` waits on `stateCv_` until `activeWindow().target` matches `target` (ASCII case-insensitive) or `timeout` expires.

## Concurrency and lifecycle ownership

- `Session` remains owned exclusively by the single `asio::io_context` thread.
- `executeInput()` acquires `lifecycleMutex_`, rejects calls with `ActionError::NotRegistered` when disconnected, and marshals onto `ioContext_` via `std::promise`.
- Outbound `QUIT` sets a `disconnectAfterFlush_` flag on the `io_context` thread so `onWriteComplete` closes the socket and transitions to `Disconnected` strictly after `QUIT` bytes flush to the TCP peer.
- Published snapshots under `mutex_` include `state_`, `nick_`, `serverName_`, `channels_`, `windows_`, `activeWindow_`, and `buffers_`.

## Observable acceptance criteria

1. `parseUserCommand` passes table tests for plain text, `/join`, `/part` (bare, channel-only, channel + reason, active-channel reason), `/msg` (preserving spaces), `/window` and `/win` (number, `next`, `prev`, target name), `/quit` (with and without reason), case-insensitive command names, and `EmptyInput`, `UnknownCommand`, and `MissingArgument` errors.
2. Pure `Session` unit tests verify Window 1 is `"status"`, self `JOIN` opens and activates `#chan1` (Window 2) and `#chan2` (Window 3), messages to inactive windows set `hasActivity = true`, `/window` switching by number, name, `next`, and `prev` updates `activeWindow()` and clears `hasActivity`, plain text sends to the active channel and rejects `"status"` with `CannotSendToStatus`, and self `PART` closes the channel window and renumbers remaining windows cleanly.
3. Against `FakeIrcServer`, `IrcClient::executeInput` handles `/join #jak`, `/join #dev`, plain chat input in `#dev`, `/window 2` (or `/window #jak`), `/msg carol hi carol`, `/part #dev bye`, and `/quit cya`, sending exact `JOIN`, `PRIVMSG`, `PART`, and `QUIT` wire messages in order and transitioning to `Disconnected` after `QUIT` flushes.
4. `IrcClient::viewState("17:20", "/window 2")` passed to `irc::tui::renderToString` reflects the switched window number, active target, and active buffer lines on the rendered 80x8 BitchX frame.
5. Calling `IrcClient::executeInput` while disconnected returns `ActionError::NotRegistered` cleanly without hanging.
6. `libs/irc-core` remains pure with zero IO, Asio, or thread headers and links only `irc-proto` and `jak_options`.
7. `libs/irc-proto`, `libs/irc-tui`, `apps/irc-app/src/main.cpp`, `vcpkg.json`, and `scripts/verify.sh` remain untouched.
8. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/006-windows.md`, `tests/windows_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on the missing command parser and multi-window APIs. Do not edit `tests/windows_test.cpp` during implementation without human approval.

`tests/windows_test.cpp` contains pure unit tests for `parseUserCommand` and multi-window `Session` state plus end-to-end `IrcClient` + `FakeIrcServer` + `irc::tui::renderToString` integration tests with bounded timeouts.

## Files this slice may touch

- `slices/006-windows.md`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/command.hpp`
- `libs/irc-core/src/command.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/windows_test.cpp`

Files this slice must not edit:

- `scripts/verify.sh`
- `AGENTS.md`
- `loop/LOOP.md`
- `vcpkg.json`
- `libs/irc-proto/*`
- `libs/irc-tui/*`
- `apps/irc-app/src/main.cpp`
- `tests/hello_test.cpp`
- `tests/parser_test.cpp`
- `tests/fake_server_test.cpp`
- `tests/connect_test.cpp`
- `tests/join_privmsg_test.cpp`
- `tests/tui_skeleton_test.cpp`
- `tests/support/*`

## Commit sequence

1. Commit `slices/006-windows.md`, `tests/CMakeLists.txt`, and `tests/windows_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core` (`CMakeLists.txt`, `command.{hpp,cpp}`, `session.{hpp,cpp}`) and `apps/irc-app` (`client.{hpp,cpp}`).

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/006-windows` on branch `slice/006-windows`.
