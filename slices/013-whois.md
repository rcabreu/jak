# 013 WHOIS command and reply formatting

## Goal

Add `/whois <nick>` (and `/whois <server> <nick>`) command parsing and execution in pure `libs/irc-core`, format incoming WHOIS reply numerics (`311`, `312`, `313`, `317`, `318`, `319`, `330`, `671`) cleanly in the active window so the user sees results right where they ran `/whois`, and verify the full flow end to end through `IrcClient` against `FakeIrcServer`.

## Architecture and data shape

`libs/irc-core` owns `WhoisCommand`, `Session::whois()`, `Session::executeInput()` handling for `/whois`, and structured WHOIS numeric formatters with zero IO. `apps/irc-app`, `libs/irc-proto`, and `libs/irc-tui` require no code changes because `IrcClient` already routes `Session::executeInput()` outbound messages and inbound server numerics into `Session`.

1. Command parser extension in `libs/irc-core` (`libs/irc-core/include/irc/core/command.hpp`, `libs/irc-core/src/command.cpp`) in namespace `irc::core`:
   - Add `struct WhoisCommand { std::string nick; std::optional<std::string> server; bool operator==(const WhoisCommand &) const = default; };` to `UserCommand`.
   - `/whois <nick>` parses as `WhoisCommand{nick, std::nullopt}` (also accepts `/wi` as a BitchX alias).
   - `/whois <server> <nick>` parses as `WhoisCommand{nick, server}`.
   - `/whois` with no arguments returns `InputError::MissingArgument`.

2. Outbound `whois` and inbound WHOIS numeric formatting in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `libs/irc-core/src/session.cpp`):
   - Add `[[nodiscard]] std::expected<irc::proto::Message, CommandError> whois(std::string_view nick, std::optional<std::string_view> server = std::nullopt) const`:
     - Validates `ConnectionState::Registered`, `isValidTarget(nick)`, and optional `isValidTarget(*server)`.
     - Emits `WHOIS <nick>` or `WHOIS <server> <nick>`.
   - Extend `Session::executeInput()` to handle `WhoisCommand` via `executeWhois`.
   - Add explicit handlers in `Session::handleSessionEvent` for WHOIS numerics, appending formatted `EntryKind::System` lines to the active window buffer (`windows_[activeWindowIndex_].target`):
     - `311` (`RPL_WHOISUSER`, params `{me, nick, user, host, "*", realname}`): `"[WHOIS <nick>] <user>@<host> (<realname>)"`.
     - `312` (`RPL_WHOISSERVER`, params `{me, nick, server, info}`): `"[WHOIS <nick>] server: <server> (<info>)"` (or without `(<info>)` when info is empty).
     - `313` (`RPL_WHOISOPERATOR`, params `{me, nick, text}`): `"[WHOIS <nick>] <text>"`.
     - `317` (`RPL_WHOISIDLE`, params `{me, nick, seconds, [signon], text}`): `"[WHOIS <nick>] idle: <formattedDuration>"` (formatted cleanly as `Xd Xh Xm Xs` omitting leading zero units, such as `"45s"`, `"2m 5s"`, `"1h 3m 2s"`).
     - `318` (`RPL_ENDOFWHOIS`, params `{me, nick, text}`): `"[WHOIS <nick>] End of WHOIS"`.
     - `319` (`RPL_WHOISCHANNELS`, params `{me, nick, channels}`): `"[WHOIS <nick>] channels: <channels>"`.
     - `330` (`RPL_WHOISACCOUNT`, params `{me, nick, account, text}`): `"[WHOIS <nick>] account: <account>"`.
     - `671` (`RPL_WHOISSECURE`, params `{me, nick, text}`): `"[WHOIS <nick>] <text>"`.

## Observable acceptance criteria

1. `parseUserCommand` parses `/whois bob`, `/WHOIS bob`, `/wi bob`, and `/whois irc.undernet.org bob`, and returns `InputError::MissingArgument` for `/whois` and `/whois   `.
2. `Session::whois` and `Session::executeInput("/whois ...")` validate `Registered` state and valid targets, emitting `WHOIS <nick>` or `WHOIS <server> <nick>`.
3. Pure `Session` unit tests verify `311`, `312`, `313`, `317` (seconds, minutes, hours, days), `318`, `319`, `330`, and `671` format cleanly and append to the currently active window (tested while `#jak` is active, not hidden in `status`).
4. Against `FakeIrcServer`, `IrcClient` joins `#jak`, runs `executeInput("/whois bob")`, receives `311`, `312`, `319`, `330`, `317`, and `318`, and exposes the formatted WHOIS lines directly in `client.bufferLines("#jak")`.
5. `libs/irc-core` remains pure with zero IO or thread headers; `libs/irc-proto`, `libs/irc-tui`, `apps/irc-app`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
6. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/BACKLOG.md`, `slices/013-whois.md`, `tests/whois_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `WhoisCommand` and `Session::whois`. Do not edit `tests/whois_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/BACKLOG.md`
- `slices/013-whois.md`
- `libs/irc-core/include/irc/core/command.hpp`
- `libs/irc-core/src/command.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `tests/CMakeLists.txt`
- `tests/whois_test.cpp`

## Commit sequence

1. Commit `slices/BACKLOG.md`, `slices/013-whois.md`, `tests/CMakeLists.txt`, and `tests/whois_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/013-whois` on branch `slice/013-whois`.
