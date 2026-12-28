# 017 Connection liveness and disconnect visibility

## Goal

Prevent idle NAT/firewall disconnects and eliminate silent half-open sessions by enabling OS TCP keepalive, running a pure client `PING`/`PONG` liveness watchdog, closing transport immediately on server `ERROR`, surfacing disconnect and `ERROR` notices in the active channel window, and highlighting `[disconnected]` in red on the status bar.

## Architecture and data shape

`libs/irc-core` owns `KeepaliveConfig` and the pure deterministic `ConnectionWatchdog` state machine (explicit `steady_clock::time_point` arguments, zero IO or threads), plus `Session::takeServerErrorReason()` and active-window disconnect/`ERROR` notices. `libs/irc-tui` renders `[disconnected]` with bold white text on a red background in `renderStatusBar` while keeping plain-text output unchanged. `apps/irc-app` enables `SO_KEEPALIVE` (plus best-effort OS keepalive tuning), wires `ConnectionWatchdog` onto an Asio `steady_timer` after `001` registration, closes immediately on `takeServerErrorReason()`, and triggers `handleTransportClosed("Ping timeout")` on watchdog timeout.

1. Pure liveness watchdog and session notices in `libs/irc-core` (`libs/irc-core/include/irc/core/watchdog.hpp`, `src/watchdog.cpp`, `include/irc/core/session.hpp`, `src/session.cpp`, `libs/irc-core/CMakeLists.txt`):
   - `struct KeepaliveConfig` with `defaultPingInterval = 60000ms`, `defaultPongTimeout = 30000ms`, `enabled()`, and `valid()`.
   - `enum class WatchdogAction { None, SendPing, TimedOut };`
   - `struct WatchdogDecision { WatchdogAction action; std::string token; std::optional<std::chrono::steady_clock::time_point> nextDeadline; };`
   - `class ConnectionWatchdog` with `start(now)`, `onActivity(now)`, `poll(now)` emitting `SendPing` with monotonic token `"jak-keepalive-<N>"` at `pingInterval` and `TimedOut` after `pongTimeout` with no inbound activity, and `stop()`.
   - `Session::handleError` appends `"ERROR: <reason>"` to `status` and (when `activeWindowIndex_ != 0`) to the active window, and stores the reason for `takeServerErrorReason()`.
   - `Session::onDisconnected` appends `formatDisconnectText(reason)` to `status`, marks `status` activity when inactive, and (when `activeWindowIndex_ != 0`) also appends to the active window.

2. High-contrast disconnected indicator in `libs/irc-tui` (`libs/irc-tui/src/view.cpp`):
   - In `renderStatusBar`, render `[disconnected]` in bold `ftxui::Color::White` on `ftxui::Color::Red` background when `state.connectionState == ConnectionState::Disconnected`.
   - Keep `renderToString` character output identical to existing snapshots.

3. Socket keepalive, watchdog timer, and `ERROR` teardown in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `src/client.cpp`):
   - Extend `ConnectConfig` with `irc::core::KeepaliveConfig keepalive{};` and validate `config.keepalive.valid()` in `isValidConfig`.
   - Enable `asio::socket_base::keep_alive(true)` plus best-effort macOS/Linux TCP keepalive tuning in `connectTcpSocket`.
   - Run `ConnectionWatchdog` on an Asio `steady_timer` once `ConnectionState::Registered` is reached, resetting on every inbound server line, sending `PING <token>` on `SendPing`, and calling `handleTransportClosed("Ping timeout")` on `TimedOut`.
   - On `takeServerErrorReason()` in `handleIncomingLine`, immediately call `handleTransportClosed(*reason)` and break out of `consumeReadBytes` once closed.

## Observable acceptance criteria

1. `ConnectionWatchdog` defaults to `60000ms`/`30000ms`, transitions `None -> SendPing` with monotonic tokens at `pingInterval`, resets on `onActivity`, emits `TimedOut` after `pongTimeout` with no activity, stays inert when disabled (`0ms`/`0ms`) or stopped, and rejects half-configured intervals via `valid()`.
2. `Session` surfaces `ERROR` and disconnect notices in both `status` and the active channel window (without duplicating on `status`), marks `status` activity when inactive, and exposes `takeServerErrorReason()` once.
3. `renderToString` keeps `[disconnected]` text identical while `renderToAnsi` emits red background styling for `ConnectionState::Disconnected`.
4. Against `FakeIrcServer` that never replies `PONG` and never closes TCP, `IrcClient` detects the silent peer over both TCP and TLS, transitions to `Disconnected`, triggers `onUpdate`, and logs `"Disconnected from server (Ping timeout)"` in both `status` and `#jak`.
5. Against `FakeIrcServer` that answers multiple consecutive client `PING`s with `PONG`, `IrcClient` stays `Registered` across multiple keepalive intervals.
6. Against `FakeIrcServer` that sends `ERROR :Closing Link: ...` without closing TCP, `IrcClient` transitions immediately to `Disconnected` and logs both `ERROR:` and `Disconnected from server` in both `status` and `#jak`.
7. `libs/irc-core` remains pure with zero IO or thread headers; `libs/irc-tui` public headers leak zero `<ftxui/...>`; `libs/irc-proto`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched; `./scripts/verify.sh` exits 0 in `dev` and `asan`.

## Acceptance tests

Commit `slices/017-connection-liveness.md`, `tests/connection_liveness_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `irc/core/watchdog.hpp`. Do not edit `tests/connection_liveness_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/017-connection-liveness.md`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/watchdog.hpp`
- `libs/irc-core/src/watchdog.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/src/view.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/connection_liveness_test.cpp`

## Commit sequence

1. Commit `slices/017-connection-liveness.md`, `tests/CMakeLists.txt`, and `tests/connection_liveness_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/017-connection-liveness` on branch `slice/017-connection-liveness`.
