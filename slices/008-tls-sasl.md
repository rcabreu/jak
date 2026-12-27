# 008 TLS transport and SASL PLAIN

## Goal

Add OpenSSL-backed TLS transport with peer certificate and hostname verification in `apps/irc-app` and `FakeIrcServer`, add pure IRCv3 CAP and SASL PLAIN authentication in `libs/irc-core`, and verify both plain and TLS plus SASL flows end to end against `FakeIrcServer` with ephemeral in-memory certificates.

## Architecture and data shape

`libs/irc-core` owns pure RFC 4648 base64 encoding, SASL PLAIN payload formatting and 400-byte chunking, and the CAP/SASL state machine in `Session` with zero IO and zero OpenSSL headers. `apps/irc-app` owns the Asio TLS stream wrapper, certificate trust configuration, and SNI/hostname verification behind `IrcClient`'s Pimpl boundary. `tests/support/fake_irc_server` adds opt-in TLS using an ephemeral in-memory self-signed X.509 certificate generated via OpenSSL RAII handles so no static private keys or temporary files are needed.

1. Dependencies and build wiring (`vcpkg.json`, `libs/irc-core/CMakeLists.txt`, `apps/irc-app/CMakeLists.txt`, `tests/CMakeLists.txt`):
   - Add `"openssl"` to `vcpkg.json`.
   - Add `src/sasl.cpp` to `irc-core` (linking only `PUBLIC irc-proto` and `PRIVATE jak_options`).
   - Find `OpenSSL` and link `OpenSSL::SSL` and `OpenSSL::Crypto` privately to `irc-app-lib` and `jak_fake_server`.

2. Pure SASL PLAIN codec in `libs/irc-core` (`libs/irc-core/include/irc/core/sasl.hpp`, `libs/irc-core/src/sasl.cpp`) in namespace `irc::core`:
   - `struct SaslCredentials { std::string username; std::string password; std::string authzid; bool operator==(const SaslCredentials &) const = default; };`
   - `enum class SaslState { Disabled, NegotiatingCap, Authenticating, Succeeded, Failed };`
   - `[[nodiscard]] std::string base64Encode(std::string_view input)` implements RFC 4648 base64 encoding.
   - `[[nodiscard]] std::string encodeSaslPlain(const SaslCredentials &credentials)` base64-encodes `authzid + '\0' + username + '\0' + password`.
   - `[[nodiscard]] std::vector<std::string> chunkSaslPayload(std::string_view encoded)` splits `encoded` into 400-byte chunks and appends a final `"+"` chunk when `encoded` is empty or its length is an exact multiple of 400 per IRCv3 SASL 3.1.

3. Pure CAP and SASL state machine in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `libs/irc-core/src/session.cpp`):
   - Extend constructor with a defaulted parameter so all existing callers stay unchanged:
     `explicit Session(Identity identity, std::optional<SaslCredentials> sasl = std::nullopt);`
   - Add observer `[[nodiscard]] SaslState saslState() const`.
   - When `sasl` is absent, `saslState()` is `SaslState::Disabled` and `onConnected()` emits `{NICK, USER}` unchanged.
   - When `sasl` is present, `onConnected()` sets `saslState_ = SaslState::NegotiatingCap` and emits `CAP LS 302`, `NICK`, and `USER`.
   - Inbound `onMessage()` additions (returning outbound replies directly):
     - `CAP * LS` (single-line and multiline `CAP * LS * :...` followed by final `CAP * LS :...`): checks for bare `sasl` or `sasl=...` containing `PLAIN` (case-insensitively). On the final `LS`, emits `CAP REQ :sasl` when supported, or sets `saslState_ = SaslState::Failed`, appends `"SASL not supported by server"` (`EntryKind::System`) to `status`, and emits `CAP END`.
     - `CAP * ACK` with `sasl`: sets `saslState_ = SaslState::Authenticating` and emits `AUTHENTICATE PLAIN`.
     - `CAP * NAK` with `sasl`: sets `saslState_ = SaslState::Failed`, appends `"SASL capability rejected"` (`EntryKind::System`) to `status`, and emits `CAP END`.
     - `AUTHENTICATE +` while `Authenticating`: emits one `AUTHENTICATE <chunk>` message per chunk returned by `chunkSaslPayload(encodeSaslPlain(*sasl_))`.
     - `900` (`RPL_LOGGEDIN`): appends system entry to `status` buffer.
     - `903` (`RPL_SASLSUCCESS`): sets `saslState_ = SaslState::Succeeded`, appends system entry to `status`, and emits `CAP END`.
     - `904`, `905`, `906` (`ERR_SASLFAIL`, `ERR_SASLTOOLONG`, `ERR_SASLABORTED`): sets `saslState_ = SaslState::Failed`, appends system entry to `status`, and emits `CAP END`.
     - `907` (`ERR_SASLALREADY`): sets `saslState_ = SaslState::Succeeded` and emits `CAP END`.
   - `onDisconnected()` preserves `saslState_` until the next `onConnected()` so callers can inspect `Succeeded` or `Failed` after server-initiated disconnects.

4. TLS transport and SASL wiring in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `apps/irc-app/src/client.cpp`):
   - Add `struct TlsConfig { bool enabled = false; bool verifyPeer = true; std::string caCertPem; std::string caCertFile; std::string serverName; bool operator==(const TlsConfig &) const = default; };`.
   - Extend `ConnectConfig` with default-initialized `TlsConfig tls;` and `std::optional<irc::core::SaslCredentials> sasl;`.
   - Extend `ConnectError` with `TlsConfigFailed` and `TlsHandshakeFailed`.
   - Add `[[nodiscard]] irc::core::SaslState saslState() const` and `[[nodiscard]] bool isTls() const` on `IrcClient`.
   - Reject `ConnectConfig` with `ConnectError::InvalidConfig` when `sasl` is set and either `username` or `password` is empty.
   - When `tls.enabled` is true, build a TLS 1.2+ `asio::ssl::context`, load `caCertPem` or `caCertFile` or system default verify paths (returning `ConnectError::TlsConfigFailed` on invalid PEM or unreadable file), enforce peer verification and `asio::ssl::host_name_verification` (against `serverName` or `host`) when `verifyPeer` is true, set SNI, connect TCP (`ConnectError::ConnectFailed` on failure), and run client TLS handshake (`ConnectError::TlsHandshakeFailed` on untrusted cert, hostname mismatch, or non-TLS peer).
   - Pass `config.sasl` into `Session` and publish `saslState_` in `publishSnapshot()`.
   - Keep `<asio.hpp>` and `<openssl/...>` completely out of `apps/irc-app/include/irc/app/client.hpp`.

5. Opt-in TLS support in `FakeIrcServer` (`tests/support/fake_irc_server.hpp`, `tests/support/fake_irc_server.cpp`):
   - Add `struct FakeServerOptions { bool enableTls = false; std::string commonName = "localhost"; };`.
   - Add overload `FakeIrcServer(std::vector<ScriptStep> script, FakeServerOptions options)` while keeping `explicit FakeIrcServer(std::vector<ScriptStep> script = {})` unchanged.
   - Add `[[nodiscard]] std::string certPem() const` returning the ephemeral self-signed PEM certificate (ECDSA P-256, `CA:TRUE`, `SAN=IP:127.0.0.1,DNS:<commonName>`) when TLS is enabled, or an empty string otherwise.
   - Perform async server TLS handshake on accepted connections and handle handshake failures cleanly without hanging or leaking.

## Observable acceptance criteria

1. `base64Encode`, `encodeSaslPlain`, and `chunkSaslPayload` match RFC 4648 and IRCv3 SASL 3.1 test vectors, including empty input, padding cases, optional `authzid`, payloads longer than 400 bytes, and an exact 400-byte payload appending `"+"`.
2. Pure `Session` unit tests verify full `CAP LS 302` (single-line and multiline), `CAP REQ :sasl`, `CAP ACK`, `AUTHENTICATE PLAIN`, `AUTHENTICATE +`, payload emission, `900`/`903` success + `CAP END`, `904` failure + `CAP END`, `CAP NAK` fallback, server missing `sasl` fallback, and unchanged `{NICK, USER}` handshake when SASL is disabled.
3. Against a TLS-enabled `FakeIrcServer`, `IrcClient` connects over TLS with `caCertPem = server.certPem()` and `verifyPeer = true`, completes SASL PLAIN authentication and registration (`saslState() == SaslState::Succeeded`, `isTls() == true`), joins `#jak`, and exchanges `PRIVMSG` over the encrypted socket.
4. `IrcClient::connect` rejects invalid SASL credentials with `ConnectError::InvalidConfig`, invalid `caCertPem` with `ConnectError::TlsConfigFailed`, untrusted server certificates with `ConnectError::TlsHandshakeFailed`, and wrong `serverName` hostname mismatch with `ConnectError::TlsHandshakeFailed`, while succeeding when `verifyPeer = false` against a self-signed cert.
5. Against a TLS `FakeIrcServer` returning `904`, `IrcClient` transitions `saslState()` to `SaslState::Failed` and finishes registration via `CAP END` without hanging.
6. `libs/irc-core` remains pure with zero IO, OpenSSL, Asio, or thread headers; `apps/irc-app/include/irc/app/client.hpp` hides `<asio.hpp>` and `<openssl/...>`.
7. `libs/irc-proto`, `libs/irc-tui`, `apps/irc-app/src/main.cpp`, `scripts/verify.sh`, and all existing test files remain untouched.
8. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/008-tls-sasl.md`, `tests/tls_sasl_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on the missing `irc/core/sasl.hpp`, `TlsConfig`, and `FakeServerOptions`. Do not edit `tests/tls_sasl_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/008-tls-sasl.md`
- `vcpkg.json`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/sasl.hpp`
- `libs/irc-core/src/sasl.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `apps/irc-app/CMakeLists.txt`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/support/fake_irc_server.hpp`
- `tests/support/fake_irc_server.cpp`
- `tests/tls_sasl_test.cpp`

Files this slice must not edit:

- `scripts/verify.sh`
- `AGENTS.md`
- `loop/LOOP.md`
- `libs/irc-proto/*`
- `libs/irc-tui/*`
- `apps/irc-app/src/main.cpp`
- `tests/hello_test.cpp`
- `tests/parser_test.cpp`
- `tests/fake_server_test.cpp`
- `tests/connect_test.cpp`
- `tests/join_privmsg_test.cpp`
- `tests/tui_skeleton_test.cpp`
- `tests/windows_test.cpp`
- `tests/nicklist_topic_test.cpp`

## Commit sequence

1. Commit `slices/008-tls-sasl.md`, `tests/CMakeLists.txt` (test source entry), and `tests/tls_sasl_test.cpp` first so acceptance tests fail before implementation.
2. Commit `vcpkg.json`, `libs/irc-core`, `apps/irc-app`, `tests/CMakeLists.txt` (OpenSSL link), and `tests/support/fake_irc_server` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/008-tls-sasl` on branch `slice/008-tls-sasl`.
