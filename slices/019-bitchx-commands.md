# 019 Classic BitchX slash commands

## Goal

Add the missing classic BitchX slash commands across `libs/irc-core` and `apps/irc-app`: `/server` (switch servers), `/disconnect` (disconnect while keeping the app open), `/away [reason]` and `/back`, `/list [filter]` (with formatted `321`/`322`/`323` output), `/dns <nick|hostname>` (direct hostname lookup and `USERHOST` `302` nick lookup via an injectable resolver), `/kick`, `/ban`, `/kb`, `/voice`, and `/devoice`, while preserving existing `/nick <new_nickname>`.

## Architecture and data shape

`libs/irc-core` owns parsing for all new slash commands, pure IRC wire generation and reply numeric formatting (`301`/`305`/`306` away replies, `321`/`322`/`323` channel list replies, `302` `USERHOST` parsing), and pure `isHostnameOrAddress` / `extractUserhostHost` helpers with zero IO or threads. `apps/irc-app` owns `IrcClient::switchServer`, injectable `DnsResolver` (defaulting to Asio `tcp::resolver` in production and mockable in tests so zero real network lookups occur during `ctest`), `IrcClient::resolveDnsHost`, `302` DNS drain in `handleIncomingLine`, and `dispatchUiAction` handling for `/server`, `/disconnect`, and `/dns`.

1. Command parser extensions in `libs/irc-core` (`libs/irc-core/include/irc/core/command.hpp`, `src/command.cpp`):
   - `ServerCommand { std::string host; std::optional<std::uint16_t> port; bool tls = false; }` supporting `/server <host>`, `/server <host> <port>`, `/server <host>:<port>`, `/server <host> +<port>`, and `/server <host>:+<port>`.
   - `DisconnectCommand { std::optional<std::string> reason; }`
   - `AwayCommand { std::optional<std::string> reason; }` (shared by `/away [reason]` and `/back`).
   - `ListCommand { std::optional<std::string> filter; }`
   - `DnsCommand { std::string target; }`
   - `KickCommand { std::optional<std::string> channel; std::string nick; std::optional<std::string> reason; }`
   - `BanCommand { std::optional<std::string> channel; std::string target; }`
   - `KickBanCommand { std::optional<std::string> channel; std::string nick; std::optional<std::string> reason; }`
   - `VoiceCommand { std::optional<std::string> channel; std::string nick; }`
   - `DevoiceCommand { std::optional<std::string> channel; std::string nick; }`

2. Session execution and reply numerics in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `src/session.cpp`):
   - Pure helpers `isHostnameOrAddress(target)` and `extractUserhostHost(reply, nick)`, plus `DnsLookupRequest { std::string nick; std::string host; }`.
   - `Session::isAway()` updated on `306` (`RPL_NOWAWAY`) and `305` (`RPL_UNAWAY`), reset on `onConnected()` / `onDisconnected()`; `301` (`RPL_AWAY`) formatted as `"[AWAY] <nick>: <text>"` in active window.
   - `321`/`322`/`323` formatted in active window (`"Channel list:"`, `"LIST <chan> (<count>): <topic>"`, `"End of /LIST"`).
   - `302` (`RPL_USERHOST`) drains `pendingDnsNick_` into `takeDnsLookup()` when matched or logs `"DNS: No such nick <nick>"`.
   - `/disconnect [reason]` emits `QUIT [reason]` (when registered) with `quitRequested = true` so `IrcClient` flushes `QUIT` and closes the socket while `dispatchUiAction` returns `false` to keep the TUI open.
   - `/kick` emits `KICK <channel> <nick> [reason]`; `/ban` emits `MODE <channel> +b <mask>` (turning bare `nick` into `nick!*@*`); `/kb` emits `MODE <channel> +b <mask>` followed by `KICK <channel> <nick> [reason]`; `/voice` emits `MODE <channel> +v <nick>`; `/devoice` emits `MODE <channel> -v <nick>`.

3. Server switching and injectable DNS lookup in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `src/client.cpp`, `src/cli.cpp`):
   - `using DnsResolver = std::function<std::vector<std::string>(std::string_view host)>;`
   - `IrcClient::switchServer(host, port, tls)` disconnects the current server and connects to the new host using the saved identity/theme/scrollback/keepalive settings (or default `"jak"` identity if started offline).
   - `IrcClient::setDnsResolver(DnsResolver)` and `IrcClient::resolveDnsHost(host)` format results as `"DNS <host>: <addrs>"` (or `"DNS <host>: lookup failed"`); `302` replies drained in `handleIncomingLine` format as `"DNS <nick> (<host>): <addrs>"` (or `"DNS <nick> (<host>): lookup failed"`).
   - `dispatchUiAction` routes `ServerCommand`, `DisconnectCommand`, and hostname `DnsCommand` locally without exiting the TUI.

## Observable acceptance criteria

1. `parseUserCommand` parses `/server` (plain, port, `host:port`, `+port`, `host:+port`), `/disconnect`, `/away`, `/back`, `/list`, `/dns`, `/kick`, `/ban`, `/kb`, `/voice`, `/devoice`, and `/nick`, and rejects missing or invalid arguments with `InputError::MissingArgument`.
2. `Session::executeInput` emits exact IRC wire messages for `/away`, `/back`, `/list`, `/kick`, `/ban`, `/kb` (ban then kick), `/voice`, `/devoice`, `/nick`, `/disconnect`, and nickname `/dns` (`USERHOST`), and formats `301`/`305`/`306`, `321`/`322`/`323`, and `302` numerics in the active window.
3. Against two `FakeIrcServer` instances, `dispatchUiAction` executes `/server` to switch cleanly from server 1 to server 2 (keeping TUI open), executes `/disconnect` to flush `QUIT` and transition to `Disconnected` without exiting the TUI, and executes `/away`, `/back`, `/list`, `/kick`, `/ban`, `/kb`, `/voice`, `/devoice`, and `/nick` end to end.
4. With an injected `DnsResolver` (zero real network DNS), `/dns example.org` resolves directly into the active window and `/dns bob` sends `USERHOST bob`, parses `302`, resolves bob's host, and logs `"DNS bob (bob.example.net): 198.51.100.7"` in the active window.
5. `libs/irc-core` remains pure with zero IO or thread headers; `libs/irc-tui` public headers leak zero `<ftxui/...>`; `libs/irc-proto`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
6. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/019-bitchx-commands.md`, `tests/bitchx_commands_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing command types. Do not edit `tests/bitchx_commands_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/019-bitchx-commands.md`
- `libs/irc-core/include/irc/core/command.hpp`
- `libs/irc-core/src/command.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `apps/irc-app/src/cli.cpp`
- `tests/CMakeLists.txt`
- `tests/bitchx_commands_test.cpp`

## Commit sequence

1. Commit `slices/019-bitchx-commands.md`, `tests/CMakeLists.txt`, and `tests/bitchx_commands_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core` and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/019-bitchx-commands` on branch `slice/019-bitchx-commands`.
