# 003 Connect, NICK/USER registration, and PING/PONG

## Goal

Implement IRC connection registration (`NICK` and `USER`) and automatic `PING`/`PONG` keepalive by splitting pure session state into `libs/irc-core` and Asio TCP transport into `apps/irc-app`, verified end to end against `FakeIrcServer`.

## Architecture and data shape

Following `AGENTS.md`, `libs/irc-core` owns pure client session state with no IO or Asio dependency, while `apps/irc-app` owns the Asio TCP transport and glue.

1. Pure state machine in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `libs/irc-core/src/session.cpp`) in namespace `irc::core`:
   - `ConnectionState` enum values are `Disconnected`, `Connecting`, `Registering`, and `Registered`.
   - `Identity` struct has `std::string nick`, `std::string user`, and `std::string realName`, with defaulted `operator==`.
   - `Session` class:
     - Explicit constructor `Session(Identity identity)` starts in `ConnectionState::Disconnected`.
     - `ConnectionState state() const` returns the current connection state.
     - `const Identity &identity() const` returns the current identity.
     - `const std::string &serverName() const` returns the server name captured from `001` (empty before registration).
     - `std::vector<irc::proto::Message> onConnected()` transitions to `ConnectionState::Registering` and returns two messages: `NICK <nick>` and `USER <user> 0 * :<realName>`.
     - `std::vector<irc::proto::Message> onMessage(const irc::proto::Message &message)` handles:
       - `PING` in `Registering` or `Registered` state by returning one `PONG` message with `message.params` echoed verbatim.
       - `001` (`RPL_WELCOME`) in `Registering` state by transitioning to `ConnectionState::Registered`, recording `message.prefix->name` if present, and updating `identity_.nick` from `message.params[0]` if present.
       - Any other message by leaving state unchanged and returning an empty vector.
     - `void onDisconnected()` idempotently sets state to `ConnectionState::Disconnected`.

2. Asio TCP client in `apps/irc-app` (static library target `irc-app-lib` linked by `irc-app` and `jak_tests`; `apps/irc-app/include/irc/app/client.hpp`, `apps/irc-app/src/client.cpp`) in namespace `irc::app`:
   - Hides `<asio.hpp>` behind `std::unique_ptr<Impl>`.
   - `ConnectConfig` has `std::string host`, `std::uint16_t port = 6667`, and `irc::core::Identity identity`.
   - `ConnectError` enum values are `InvalidConfig` and `ConnectFailed`.
   - `IrcClient` class (non-copyable, non-movable, RAII destructor calls `disconnect()`):
     - `std::expected<void, ConnectError> connect(ConnectConfig config)` validates non-empty `host`, non-zero `port`, and non-empty `nick`, `user`, and `realName` (returning `ConnectError::InvalidConfig` on failure), connects over TCP via Asio (returning `ConnectError::ConnectFailed` on failure), invokes `Session::onConnected()`, sends `NICK` and `USER`, and runs the read/write loop on one background `asio::io_context` thread.
     - `void disconnect()` idempotently closes the socket on the `io_context` thread, stops the loop, joins the worker thread, transitions `Session` to `Disconnected`, and wakes state waiters.
     - `irc::core::ConnectionState state() const` returns the current published connection state.
     - `bool waitForState(irc::core::ConnectionState target, std::chrono::milliseconds timeout) const` waits on a condition variable until `state() == target` or `timeout` expires.

## Concurrency and lifecycle ownership

- One worker thread runs `asio::io_context` and solely owns the client TCP socket, `irc::core::Session`, inbound line buffer, and serialized outbound write queue (`std::deque<std::string>`).
- Shared state under `std::mutex` and `std::condition_variable` is limited to the published `ConnectionState` and `stopped_` flag.
- `disconnect()` is idempotent and safe to call multiple times, when already disconnected, or only from `~IrcClient()`.

## Observable acceptance criteria

1. `irc::core::Session` starts in `Disconnected`, emits `NICK` and `USER` on `onConnected()`, transitions to `Registered` on `001` (recording `serverName()` and normalized nick), echoes `PING` params as `PONG` in both `Registering` and `Registered` states, and returns to `Disconnected` on `onDisconnected()`.
2. `IrcClient::connect` against `FakeIrcServer` sends `NICK <nick>` and `USER <user> 0 * :<realName>`, transitions to `Registered` on `001`, replies to `PING :token-42` with `PONG :token-42`, and finishes the fake server script with exact recorded messages.
3. `IrcClient` answers a pre-welcome `PING` challenge sent before `001`, then reaches `Registered` once `001` arrives.
4. `IrcClient` handles fragmented server TCP writes delivered via `SendRaw` across multiple chunks, framing both `001` and `PING` and replying with the exact `PONG` token.
5. When `FakeIrcServer` closes the connection via `CloseConnection`, `IrcClient` transitions to `ConnectionState::Disconnected` within a bounded timeout.
6. `IrcClient::connect` returns `ConnectError::InvalidConfig` for empty host, zero port, or empty identity fields, and returns `ConnectError::ConnectFailed` when connecting to a closed loopback port while remaining `Disconnected`.
7. Calling `disconnect()` twice or destroying a connected `IrcClient` without calling `disconnect()` completes cleanly with no hangs, leaks, or ASan or UBSan errors.
8. `libs/irc-core` contains no IO or Asio headers and links only `irc-proto` and `jak_options`.
9. `libs/irc-proto` and `libs/irc-tui` remain untouched.
10. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/003-connect.md`, `tests/connect_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on the missing `Session` and `IrcClient` implementation. Do not edit `tests/connect_test.cpp` during implementation without human approval.

`tests/connect_test.cpp` contains pure unit tests for `irc::core::Session` and real loopback TCP integration tests driving `irc::app::IrcClient` against `jak::test::FakeIrcServer` with bounded timeouts.

## Files this slice may touch

- `slices/003-connect.md`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `apps/irc-app/CMakeLists.txt`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/connect_test.cpp`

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
- `tests/support/*`

## Commit sequence

1. Commit `slices/003-connect.md`, `tests/CMakeLists.txt`, and `tests/connect_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core` (`CMakeLists.txt`, `session.hpp`, `session.cpp`) and `apps/irc-app` (`CMakeLists.txt`, `client.hpp`, `client.cpp`).

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/003-connect` on branch `slice/003-connect`.
