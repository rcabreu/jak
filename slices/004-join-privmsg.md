# 004 JOIN, receive PRIVMSG, and text buffer

## Goal

Add channel joining (`JOIN`), sending and receiving `PRIVMSG`, and per-target text buffers to pure `libs/irc-core` and wire them through `apps/irc-app` so an end-to-end client joins a channel, receives messages from `FakeIrcServer`, and exposes formatted lines in a text buffer.

## Architecture and data shape

`libs/irc-core` owns `TextBuffer`, `BufferEntry`, channel membership, and `JOIN`/`PRIVMSG` state transitions with zero IO. `apps/irc-app` marshals outbound commands and publishes thread-safe buffer snapshots.

1. Text buffer in `libs/irc-core` (`libs/irc-core/include/irc/core/buffer.hpp`, `libs/irc-core/src/buffer.cpp`) in namespace `irc::core`:
   - `EntryKind` enum values are `System`, `Join`, and `Message`.
   - `BufferEntry` struct has `EntryKind kind`, `std::string sender`, and `std::string text`, with defaulted `operator==`.
   - `formatEntry(const BufferEntry &entry)` returns a display line:
     - `EntryKind::Message` formats `"<" + sender + "> " + text`.
     - `EntryKind::Join` formats `"*** " + sender + " has joined " + text`.
     - `EntryKind::System` formats `"*** " + text`.
   - `TextBuffer` class:
     - `void append(BufferEntry entry)` appends one entry in arrival order.
     - `const std::vector<BufferEntry> &entries() const` returns stored entries.
     - `std::vector<std::string> formattedLines() const` returns `formatEntry` applied to each entry in order.

2. Session extensions in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `libs/irc-core/src/session.cpp`) in namespace `irc::core`:
   - `CommandError` enum values are `NotRegistered`, `InvalidChannel`, `InvalidTarget`, and `InvalidText`.
   - `std::expected<irc::proto::Message, CommandError> join(std::string_view channel)`:
     - Returns `CommandError::NotRegistered` unless `state() == ConnectionState::Registered`.
     - Validates `channel` starts with `#` or `&`, has length at least 2, and contains no spaces, commas, or control chars (`\r`, `\n`, `\0`, `\x07`); otherwise returns `CommandError::InvalidChannel`.
     - Returns `JOIN <channel>`. Membership is updated when the server echoes `JOIN`.
   - `std::expected<irc::proto::Message, CommandError> sendPrivmsg(std::string_view target, std::string_view text)`:
     - Returns `CommandError::NotRegistered` unless `state() == ConnectionState::Registered`.
     - Validates non-empty `target` with no spaces or control chars (`InvalidTarget`) and non-empty `text` with no `\r`, `\n`, or `\0` (`InvalidText`).
     - Appends a local echo `BufferEntry{EntryKind::Message, identity_.nick, std::string(text)}` to the target buffer and returns `PRIVMSG <target> :<text>`.
   - Inbound `Session::onMessage(const irc::proto::Message &message)` extensions:
     - `001` (`RPL_WELCOME`): if `params.size() >= 2`, appends `BufferEntry{EntryKind::System, serverName_, params[1]}` to the `"status"` buffer.
     - `JOIN`: when `params` is non-empty, extracts `channel = params[0]` and `sender = prefix ? prefix->name : ""`. If `sender` equals `identity_.nick` (ASCII case-insensitive), records `channel` as joined. Appends `BufferEntry{EntryKind::Join, sender, channel}` to the channel's buffer (looked up ASCII case-insensitively).
     - `PRIVMSG`: when `params.size() >= 2`, extracts `target = params[0]`, `text = params[1]`, and `sender = prefix ? prefix->name : ""`. Routes channel targets (`#` or `&`) to that channel's buffer and routes direct messages addressed to `identity_.nick` (ASCII case-insensitive) to `sender`'s buffer (falling back to `"status"` if `sender` is empty). Appends `BufferEntry{EntryKind::Message, sender, text}`.
   - Buffer and channel observers on `Session`:
     - `bool isJoined(std::string_view channel) const` checks membership ASCII case-insensitively.
     - `std::vector<std::string> channels() const` returns joined channel names in join order.
     - `const TextBuffer *buffer(std::string_view target) const` returns a non-owning pointer to the target's `TextBuffer` (ASCII case-insensitive lookup), or `nullptr` if none exists.
     - `onDisconnected()` clears joined channel membership while keeping existing buffers readable until the next `onConnected()`.

3. Client extensions in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `apps/irc-app/src/client.cpp`) in namespace `irc::app`:
   - `std::expected<void, irc::core::CommandError> join(std::string_view channel)` dispatches `Session::join` on the `io_context` thread and sends the serialized `JOIN` line.
   - `std::expected<void, irc::core::CommandError> sendPrivmsg(std::string_view target, std::string_view text)` dispatches `Session::sendPrivmsg` on the `io_context` thread, updates the published buffer snapshot, and sends the serialized `PRIVMSG` line.
   - `std::vector<std::string> channels() const` returns a thread-safe snapshot of joined channel names.
   - `std::vector<irc::core::BufferEntry> bufferEntries(std::string_view target) const` returns a snapshot of entries for `target` (empty vector if absent).
   - `std::vector<std::string> bufferLines(std::string_view target) const` returns formatted display lines for `target` (empty vector if absent).
   - `bool waitForJoined(std::string_view channel, std::chrono::milliseconds timeout) const` waits on `stateCv_` until `channel` is joined or `timeout` expires.
   - `bool waitForBufferCount(std::string_view target, std::size_t count, std::chrono::milliseconds timeout) const` waits on `stateCv_` until `target` has at least `count` entries or `timeout` expires.

## Concurrency and lifecycle ownership

- `Session` remains owned exclusively by the single `asio::io_context` worker thread.
- `join()` and `sendPrivmsg()` acquire `lifecycleMutex_`, reject calls immediately with `CommandError::NotRegistered` when disconnected, and otherwise marshal to `ioContext_` with a `std::promise` fulfilled on the `io_context` thread.
- After any `Session` mutation (handshake, inbound message, outbound `sendPrivmsg`, or disconnect), the `io_context` thread publishes updated `state_`, `channels_`, and `buffers_` snapshots under `mutex_` and notifies `stateCv_`.
- Readers only lock `mutex_` and never touch `Session` or sockets directly.

## Observable acceptance criteria

1. `TextBuffer` preserves insertion order and `formatEntry` renders `Message` as `<sender> text`, `Join` as `*** sender has joined #chan`, and `System` as `*** text`.
2. Pure `Session` unit tests verify `join()` and `sendPrivmsg()` return `NotRegistered` before `001`, reject invalid channel names, empty targets, and control characters in text, record joined channels on echoed `JOIN`, route channel `PRIVMSG` case-insensitively (`#Jak` and `#jak` share one buffer), route direct `PRIVMSG` to the sender's buffer, and locally echo outbound `sendPrivmsg()`.
3. Against `FakeIrcServer`, `IrcClient` connects, registers on `001`, calls `join("#jak")`, sends `JOIN #jak` on the wire, updates `waitForJoined("#jak", timeout)` and `channels()` upon server `JOIN` echo, and records `*** alice has joined #jak` in `#jak`'s buffer.
4. When `FakeIrcServer` sends `:bob!~bob@host PRIVMSG #jak :hello world` (both via script and live `server.sendLine`), `IrcClient` appends `<bob> hello world` to `#jak`'s buffer and `waitForBufferCount("#jak", ...)` returns `true`.
5. When `FakeIrcServer` sends a direct `:carol!~c@host PRIVMSG alice :psst`, `IrcClient` routes `<carol> psst` into the `"carol"` buffer without polluting `"#jak"`.
6. Calling `IrcClient::sendPrivmsg("#jak", "hi bob")` sends `PRIVMSG #jak :hi bob` on the wire (verified in `server.receivedMessages()`) and appends `<alice> hi bob` to `#jak`'s buffer.
7. Calling `IrcClient::join` or `sendPrivmsg` while disconnected returns `CommandError::NotRegistered` without hanging or crashing.
8. `libs/irc-core` stays pure with zero IO, Asio, or thread headers and links only `irc-proto` and `jak_options`.
9. `libs/irc-proto`, `libs/irc-tui`, and `apps/irc-app/src/main.cpp` remain untouched.
10. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/004-join-privmsg.md`, `tests/join_privmsg_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `TextBuffer` and `JOIN`/`PRIVMSG` APIs. Do not edit `tests/join_privmsg_test.cpp` during implementation without human approval.

`tests/join_privmsg_test.cpp` contains pure unit tests for `TextBuffer` and `Session` plus loopback TCP integration tests driving `IrcClient` against `FakeIrcServer` with bounded timeouts.

## Files this slice may touch

- `slices/004-join-privmsg.md`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/buffer.hpp`
- `libs/irc-core/src/buffer.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/join_privmsg_test.cpp`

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
- `tests/support/*`

## Commit sequence

1. Commit `slices/004-join-privmsg.md`, `tests/CMakeLists.txt`, and `tests/join_privmsg_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core` (`CMakeLists.txt`, `buffer.{hpp,cpp}`, `session.{hpp,cpp}`) and `apps/irc-app` (`client.{hpp,cpp}`).

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/004-join-privmsg` on branch `slice/004-join-privmsg`.
