# 012 Status diagnostics, server notices, ERROR, and command feedback

## Goal

Surface all server registration notices (`NOTICE AUTH`, `NOTICE *`, and server/service notices), `ERROR` lines, informational and error numerics (`002`–`005`, MOTD, `4xx`/`5xx`), transport disconnect reasons, and local slash-command errors in visible buffers so connection failures and server responses are never silent.

## Architecture and data shape

`libs/irc-core` owns `NOTICE` routing, `ERROR` handling, numeric fallback formatting, disconnect logging in `Session::onDisconnected(reason)`, and `Session::appendLocalNotice(text)` with zero IO. `apps/irc-app` forwards Asio transport close errors into `Session::onDisconnected(reason)`, exposes `IrcClient::appendLocalNotice(text)`, and reports `ActionError` diagnostics from `dispatchUiAction`.

1. Server and service `NOTICE` routing in `libs/irc-core` (`libs/irc-core/src/session.cpp`):
   - Keep CTCP `NOTICE` reply handling unchanged.
   - Non-CTCP `NOTICE`:
     - Channel targets (`#`/`&`) append `EntryKind::System` to that channel buffer and mark activity if inactive.
     - Pre-welcome targets (`AUTH` case-insensitively, `*`), server notices (missing prefix or prefix without `!user`), or notices to our nick from a service/user route to `status` (formatting user/service notices that have a `!user` prefix as `"-<sender>- <text>"` and server notices as `<text>`).

2. `ERROR` and unhandled numeric replies in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `src/session.cpp`):
   - Add `ERROR` handler in `Session::handleSessionEvent`: appends `"ERROR: <reason>"` (or `"ERROR: Server closed connection"` when empty) to `status` and marks `status` activity if inactive.
   - Add numeric fallback in `Session::handleSessionEvent` for 3-digit numeric commands not handled by explicit handlers:
     - Skips `params[0]` (target nick) and joins remaining non-empty params with `" "`.
     - For `4xx`/`5xx` error numerics, formats as `"[<numeric>] <text>"` and appends to `status` (marking `status` activity if inactive).
     - For other numerics (such as `002`–`005`, `251`–`255`, `372` MOTD), appends `<text>` to `status`.

3. Disconnect reason and local notices in `libs/irc-core` and `apps/irc-app` (`libs/irc-core/include/irc/core/session.hpp`, `src/session.cpp`, `apps/irc-app/include/irc/app/client.hpp`, `src/client.cpp`, `src/cli.cpp`):
   - Extend `Session::onDisconnected(std::string_view reason = "")`: when transitioning from a non-`Disconnected` state, appends `"Disconnected from server"` (or `"Disconnected from server (<reason>)"` when `reason` is non-empty) to `status`.
   - Add `void Session::appendLocalNotice(std::string_view text)` appending `EntryKind::System` to the active window buffer.
   - Add `void IrcClient::appendLocalNotice(std::string_view text)` forwarding to `Session::appendLocalNotice` (or directly into the active window snapshot buffer when disconnected) and publishing snapshot.
   - Forward Asio `error.message()` in `IrcClient::Impl::onReadComplete`/`onWriteComplete` into `handleTransportClosed(reason)` -> `session_->onDisconnected(reason)`.
   - In `dispatchUiAction` (`apps/irc-app/src/cli.cpp`), when `client.executeInput` returns an `ActionError` (other than `EmptyInput`), append a readable error notice via `client.appendLocalNotice(...)`.

## Observable acceptance criteria

1. `Session` routes `NOTICE AUTH :*** Looking up your hostname...`, `NOTICE * :*** ...`, server `NOTICE`, and service `NOTICE` (`:NickServ!services@net NOTICE alice :Identify`) to `status` without creating orphan buffers.
2. `Session` logs `ERROR :Closing Link: ...`, `433` / `465` error numerics (as `[433] ...`), and `002`/`372` MOTD lines into `status`, and logs `Disconnected from server` (with optional reason) once on `onDisconnected`.
3. Against `FakeIrcServer`, a rejected Undernet-style registration (`NOTICE AUTH`, `465`, `ERROR :Closing Link: ...`, `CloseConnection`) leaves all diagnostic messages visible in `client.bufferLines("status")` after `Disconnected`.
4. `dispatchUiAction` displays readable local feedback in the active window on `ActionError` (such as unknown slash command or sending plain text in `status`).
5. `libs/irc-core` remains pure with zero IO or thread headers; all existing 61 tests stay untouched and passing.
6. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/BACKLOG.md`, `slices/012-status-diagnostics.md`, `tests/status_diagnostics_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `Session::appendLocalNotice` and `onDisconnected(reason)`. Do not edit `tests/status_diagnostics_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/BACKLOG.md`
- `slices/012-status-diagnostics.md`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `apps/irc-app/src/cli.cpp`
- `tests/CMakeLists.txt`
- `tests/status_diagnostics_test.cpp`

## Commit sequence

1. Commit `slices/BACKLOG.md`, `slices/012-status-diagnostics.md`, `tests/CMakeLists.txt`, and `tests/status_diagnostics_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core` and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/012-status-diagnostics` on branch `slice/012-status-diagnostics`.
