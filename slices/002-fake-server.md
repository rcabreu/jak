# 002 Fake IRC server for tests

## Goal

Build a local loopback TCP fake IRC server under `tests/support/` with declarative scripted steps, live line injection, and recorded client traffic so all future network slices test against deterministic local TCP instead of a real network.

## Architecture and data shape

`FakeIrcServer` lives in test-only library `jak_fake_server` under `tests/support/`. No production library (`irc-proto`, `irc-core`, `irc-tui`, `irc-app`) links it or adds IO dependencies.

Transport uses standalone `asio` via vcpkg (already planned for `apps/irc-app` in slice 003 and slice 008), hidden behind `std::unique_ptr<Impl>` so callers do not include Asio headers.

Public header `tests/support/fake_irc_server.hpp` in namespace `jak::test`:

- `SendLine` has `std::string line`. Sends `line` normalized to one trailing `\r\n`.
- `SendRaw` has `std::string bytes`. Sends raw bytes verbatim to test TCP fragmentation and partial reads.
- `ExpectCommand` has `std::string command`. Waits for a client line whose parsed `irc::proto::Message::command` equals `command` (ASCII case-insensitive on the wire via `irc::proto::parseMessage`).
- `CloseConnection` is an empty tag struct that closes the active client socket.
- `ScriptStep` is `std::variant<SendLine, SendRaw, ExpectCommand, CloseConnection>`.
- `FakeIrcServer` class:
  - Explicit constructor `FakeIrcServer(std::vector<ScriptStep> script = {})` binds `127.0.0.1:0` on an OS-assigned ephemeral port and starts its event loop thread before returning.
  - Non-copyable, non-movable, RAII destructor calls `stop()`.
  - `std::string host() const` returns `"127.0.0.1"`.
  - `std::uint16_t port() const` returns the bound non-zero TCP port.
  - `void sendLine(std::string_view line)` schedules an outbound CRLF-terminated line on the active client connection.
  - `std::vector<std::string> receivedLines() const` returns a snapshot of all complete lines received from clients, stripped of trailing `\r\n` or `\n`.
  - `std::vector<irc::proto::Message> receivedMessages() const` parses and returns all valid IRC messages received so far via `irc::proto::parseMessage`.
  - `bool waitForConnected(std::chrono::milliseconds timeout) const` blocks on a condition variable until a client connection is accepted or `timeout` expires.
  - `bool waitForReceivedCount(std::size_t count, std::chrono::milliseconds timeout) const` blocks on a condition variable until at least `count` lines arrive or `timeout` expires.
  - `bool waitForScriptDone(std::chrono::milliseconds timeout) const` blocks on a condition variable until every step in the script finishes or `timeout` expires.
  - `void stop()` idempotently closes the acceptor and active socket, stops the `asio::io_context`, and joins the server thread.

## Concurrency and lifecycle ownership

- One worker thread runs `asio::io_context` and owns the TCP acceptor, client socket, read buffer, and script cursor.
- External calls (`sendLine`, `stop`) post work to `asio::io_context` instead of touching sockets directly.
- Shared state between the server thread and test thread is limited to recorded lines, script completion status, and shutdown state under one `std::mutex` and `std::condition_variable`.
- Every blocking wait takes a bounded timeout so failing tests never hang.
- `stop()` is idempotent and safe to call multiple times or omit before destruction.

## Observable acceptance criteria

1. Constructing `FakeIrcServer` binds `127.0.0.1` on a non-zero ephemeral port (`port() > 0`), and two concurrent `FakeIrcServer` instances bind distinct ports without collision.
2. Connecting a local TCP client to `127.0.0.1:port()` and sending `NICK`, `USER`, and `PONG` against a scripted handshake (`ExpectCommand{"NICK"}`, `ExpectCommand{"USER"}`, `SendLine{":fake.irc 001 alice :Welcome"}`, `SendLine{"PING :tok-1"}`, `ExpectCommand{"PONG"}`) delivers the scripted lines in order, records all three client lines, and causes `waitForScriptDone` to return `true`.
3. `SendRaw` delivers fragmented byte chunks verbatim so a client receives the reassembled wire line across multiple writes.
4. Client writes split across two TCP chunks (for example `"PI"` followed by `"NG :abc\r\n"`) and coalesced multi-line writes (`"NICK a\r\nUSER a 0 * :a\r\n"`) are framed into exact individual lines in `receivedLines()` and `receivedMessages()`.
5. After `waitForConnected` returns `true`, `sendLine` pushes an unsolicited server message to the connected client and the client reads the CRLF-terminated line.
6. `CloseConnection` closes the client TCP connection so the client observes EOF.
7. Destroying a `FakeIrcServer` with no client ever connecting, or calling `stop()` twice, completes cleanly without hanging, leaking, or triggering ASan or UBSan errors.
8. `waitForReceivedCount` and `waitForScriptDone` return `false` when their timeout expires without hanging.
9. A client disconnecting early does not crash or hang the server, and `stop()` still completes cleanly.
10. `libs/irc-proto`, `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` remain untouched.
11. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/002-fake-server.md`, `vcpkg.json`, `tests/CMakeLists.txt`, and `tests/fake_server_test.cpp` before implementing `FakeIrcServer` so the build fails on the missing implementation. Do not edit `tests/fake_server_test.cpp` during implementation without human approval.

`tests/fake_server_test.cpp` exercises `FakeIrcServer` strictly through real loopback TCP sockets on `127.0.0.1` using `asio::ip::tcp::socket` and covers all 9 behavioral criteria above with bounded timeouts.

## Files this slice may touch

- `slices/002-fake-server.md`
- `vcpkg.json`
- `tests/CMakeLists.txt`
- `tests/fake_server_test.cpp`
- `tests/support/fake_irc_server.hpp`
- `tests/support/fake_irc_server.cpp`

Files this slice must not edit:

- `scripts/verify.sh`
- `AGENTS.md`
- `loop/LOOP.md`
- `tests/hello_test.cpp`
- `tests/parser_test.cpp`
- Any file under `libs/` or `apps/`

## Commit sequence

1. Commit `slices/002-fake-server.md`, `vcpkg.json`, `tests/CMakeLists.txt`, and `tests/fake_server_test.cpp` first so acceptance tests fail before implementation.
2. Commit `tests/support/fake_irc_server.hpp` and `tests/support/fake_irc_server.cpp`.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/002-fake-server` on branch `slice/002-fake-server`.
