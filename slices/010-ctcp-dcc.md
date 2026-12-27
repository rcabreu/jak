# 010 CTCP VERSION, ACTION, and PING (DCC deferred)

## Goal

Add pure CTCP parsing and formatting in `libs/irc-proto`, handle CTCP `VERSION`, `ACTION` (`/me`), `PING`, and `NOTICE` replies in `libs/irc-core` (with DCC explicitly ignored and deferred), render `EntryKind::Action` lines in `libs/irc-tui`, and verify all CTCP flows end to end through `IrcClient` against `FakeIrcServer`.

## Architecture and data shape

`libs/irc-proto` owns CTCP framing (`\x01COMMAND [params]\x01`) with zero IO. `libs/irc-core` owns `EntryKind::Action`, `/me` and `/ctcp` command parsing, inbound CTCP `PRIVMSG`/`NOTICE` handling (strictly honoring the RFC anti-loop rule of never auto-replying to `NOTICE`, and ignoring `DCC` without replying), and outbound `sendAction`/`sendCtcp`. `libs/irc-tui` renders `EntryKind::Action` entries as `* <sender> <text>`. `apps/irc-app` requires no code changes because `IrcClient` already routes `Session::onMessage` replies and `Session::executeInput` outbound messages.

1. Pure CTCP framing in `libs/irc-proto` (`libs/irc-proto/include/irc/proto/ctcp.hpp`, `libs/irc-proto/src/ctcp.cpp`, `libs/irc-proto/CMakeLists.txt`) in namespace `irc::proto`:
   - `inline constexpr char ctcpDelimiter = '\x01';`
   - `struct CtcpMessage { std::string command; std::string params; bool operator==(const CtcpMessage &) const = default; };`
   - `[[nodiscard]] std::optional<CtcpMessage> parseCtcp(std::string_view text)` parses `\x01COMMAND [params]\x01` (accepting optional trailing `\x01`, normalizing `command` to ASCII uppercase, rejecting empty commands, leading spaces, control chars `\r`/`\n`/`\0`, or embedded `\x01` in `command`).
   - `[[nodiscard]] std::string formatCtcp(std::string_view command, std::string_view params = "")` formats `\x01<UPPER_COMMAND>[ <params>]\x01`.

2. Action buffer entries and slash commands in `libs/irc-core` (`libs/irc-core/include/irc/core/{buffer,command}.hpp`, `libs/irc-core/src/{buffer,command}.cpp`):
   - Extend `EntryKind` with `Action`; `formatEntry` formats `EntryKind::Action` as `"* " + sender + " " + text`.
   - Add `ActionCommand { std::string text; }` (`/me <text>`) and `CtcpCommand { std::string target; std::string command; std::string params; }` (`/ctcp <target> <command> [params]`) to `UserCommand`.

3. Session CTCP handling in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `libs/irc-core/src/session.cpp`):
   - Add `static constexpr std::string_view defaultClientVersion = "jak 0.1.0";`, `void setClientVersion(std::string version)`, and `[[nodiscard]] const std::string &clientVersion() const`.
   - Inbound `PRIVMSG` CTCP:
     - `ACTION`: appends `EntryKind::Action` to resolved target buffer and updates window activity; returns no reply.
     - `VERSION`: appends `CTCP VERSION from <sender>` (`EntryKind::System`) to `status` and returns `NOTICE <sender> :\x01VERSION <clientVersion_>\x01`.
     - `PING`: appends `CTCP PING from <sender>` (`EntryKind::System`) to `status` and returns `NOTICE <sender> :\x01PING <params>\x01`.
     - Unknown / `DCC`: appends `CTCP <COMMAND> from <sender>` (`EntryKind::System`) to `status` and returns no reply (DCC remains deferred).
   - Inbound `NOTICE`:
     - If CTCP: appends `CTCP <COMMAND> reply from <sender>: <params>` (or without `: <params>` when empty) to `status` and never emits an automatic reply.
     - Non-CTCP: appends `EntryKind::System` to resolved target buffer.
   - Outbound methods:
     - `sendAction(std::string_view target, std::string_view text)` echoes `EntryKind::Action` locally and returns `PRIVMSG <target> :\x01ACTION <text>\x01`.
     - `sendCtcp(std::string_view target, std::string_view command, std::string_view params = "")` validates target/command/params and returns `PRIVMSG <target> :<formatCtcp(command, params)>`.
     - `executeInput` handles `ActionCommand` (rejecting window 1 with `CannotSendToStatus`) and `CtcpCommand`.

4. Action rendering in `libs/irc-tui` (`libs/irc-tui/src/view.cpp`):
   - Render `EntryKind::Action` as bold accent `*`, space, bold sender, space, and themed text.

## Observable acceptance criteria

1. `parseCtcp` and `formatCtcp` parse valid CTCP messages (including lowercase commands and omitted trailing `\x01`), reject malformed or non-CTCP text, and round-trip cleanly through `irc::proto::serializeMessage` and `parseMessage`.
2. `parseUserCommand` parses `/me` and `/ctcp` (with and without params) and returns `MissingArgument` on missing required parameters.
3. Pure `Session` tests verify inbound `ACTION`, `VERSION` (default and custom client version), `PING`, ignored `DCC` (no reply), `NOTICE` CTCP reply logging with zero auto-reply, and outbound `/me` (including `CannotSendToStatus` on window 1) and `/ctcp`.
4. `irc::tui::renderToString` renders `EntryKind::Action` as `* <sender> <text>` with ANSI theme styling in `renderToAnsi` while keeping all existing snapshots identical.
5. End to end against `FakeIrcServer`, `IrcClient` auto-replies to CTCP `VERSION` and `PING` via `NOTICE`, renders inbound and outbound `ACTION` lines, sends `/ctcp` queries, and logs CTCP `NOTICE` replies to `status`.
6. `libs/irc-proto` and `libs/irc-core` remain pure with zero IO or thread headers; `apps/irc-app`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and existing test files remain untouched.
7. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/010-ctcp-dcc.md`, `tests/ctcp_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on the missing `irc/proto/ctcp.hpp`. Do not edit `tests/ctcp_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/010-ctcp-dcc.md`
- `libs/irc-proto/CMakeLists.txt`
- `libs/irc-proto/include/irc/proto/ctcp.hpp`
- `libs/irc-proto/src/ctcp.cpp`
- `libs/irc-core/include/irc/core/buffer.hpp`
- `libs/irc-core/src/buffer.cpp`
- `libs/irc-core/include/irc/core/command.hpp`
- `libs/irc-core/src/command.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/src/view.cpp`
- `tests/CMakeLists.txt`
- `tests/ctcp_test.cpp`

## Commit sequence

1. Commit `slices/010-ctcp-dcc.md`, `tests/CMakeLists.txt`, and `tests/ctcp_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-proto`, `libs/irc-core`, and `libs/irc-tui` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/010-ctcp-dcc` on branch `slice/010-ctcp-dcc`.
