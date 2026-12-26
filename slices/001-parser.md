# 001 IRC line parser and serializer

## Goal

Implement a pure IRC wire line parser and serializer in `libs/irc-proto` supporting IRCv3 message tags, structured prefixes, alpha and 3-digit numeric commands, middle parameters, and trailing parameters, proved by table tests and seeded round-trip property tests.

## Data shape and public interface

Public header `libs/irc-proto/include/irc/proto/message.hpp` in namespace `irc::proto`:

- `Tag` has `std::string key` and `std::optional<std::string> value`.
- `Prefix` has `std::string name`, `std::optional<std::string> user`, and `std::optional<std::string> host`.
- `Message` has `std::vector<Tag> tags`, `std::optional<Prefix> prefix`, `std::string command`, and `std::vector<std::string> params`. Trailing text is the last element of `params` so `JOIN :#chan` and `JOIN #chan` share one canonical representation.
- `ParseError` enum values are `EmptyMessage`, `InvalidControlChar`, `InvalidTag`, `InvalidPrefix`, `MissingCommand`, and `InvalidCommand`.
- `SerializeError` enum values are `InvalidTagKey`, `InvalidTagValue`, `InvalidPrefix`, `InvalidCommand`, and `InvalidParam`.
- `parseMessage(std::string_view line)` returns `std::expected<Message, ParseError>`.
- `serializeMessage(const Message& message)` returns `std::expected<std::string, SerializeError>`.

## Protocol rules

1. Line endings. `parseMessage` strips one optional trailing `\r\n` or `\n`. Any remaining `\r`, `\n`, or `\0` returns `ParseError::InvalidControlChar`. Empty or space-only lines return `ParseError::EmptyMessage`.
2. Tags. Optional leading `@` followed by `;`-separated tags up to ASCII space. Empty tag blocks or empty segments return `ParseError::InvalidTag`. Tag keys follow `[+][vendor/]key_name` where `vendor` uses `[A-Za-z0-9.-]+` and `key_name` uses `[A-Za-z0-9-]+`. Tag values unescape `\:` to `;`, `\s` to space, `\\` to `\`, `\r` to CR, `\n` to LF, `\<other>` to `<other>`, and drop a trailing lone `\`. Tags without `=` have `value == std::nullopt`; `key=` has `value == ""`.
3. Prefix. Optional leading `:` followed by `name[!user][@host]`. Empty prefix, empty component around `!` or `@`, or duplicate `!` or `@` returns `ParseError::InvalidPrefix`. A line with only tags or prefix and no command returns `ParseError::MissingCommand`.
4. Command. Either one or more ASCII letters normalized to uppercase, or exactly three ASCII digits. Anything else returns `ParseError::InvalidCommand`.
5. Parameters. One or more ASCII spaces separate middle parameters. A parameter starting with `:` consumes the rest of the line verbatim as the final parameter, including spaces, colons, or empty string. Trailing spaces after the last non-trailing parameter are ignored.
6. Serialization. `serializeMessage` validates tags, prefix, command, and parameters, escapes tag values (`;`, space, `\`, `\r`, `\n`), normalizes alpha commands to uppercase, prefixes the last parameter with `:` when it is empty, starts with `:`, or contains a space, and appends `\r\n`.

## Observable acceptance criteria

1. `parseMessage` passes table tests covering plain commands, numeric replies, all four `Prefix` shapes (`name`, `name!user`, `name@host`, `name!user@host`), IRCv3 tags with escaping, client-only `+vendor/key` tags, multiple spaces between tokens, empty trailing parameters, and colons inside trailing parameters.
2. `parseMessage` returns the exact `ParseError` variant for empty lines, embedded `\r`, `\n`, or `\0`, malformed tags, malformed prefixes, missing commands, and invalid commands.
3. `serializeMessage` emits valid CRLF-terminated wire lines and returns the exact `SerializeError` variant for invalid tag keys, NUL in tag values, invalid prefixes, invalid commands, and invalid middle or trailing parameters.
4. Seeded property tests generate 500 valid `Message` values and assert `parseMessage(*serializeMessage(msg)) == msg` and `serializeMessage(*parseMessage(*wire)) == *wire`.
5. Adversarial tests feed truncated prefixes of valid lines and pseudo-random byte strings to `parseMessage` and assert no crashes or sanitizer errors.
6. `libs/irc-proto` stays pure with no IO headers, no network headers, and no TUI or `irc-core` dependency.
7. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/001-parser.md`, `tests/parser_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation. Do not edit these acceptance tests during implementation without human approval.

## Files this slice may touch

- `slices/001-parser.md`
- `tests/CMakeLists.txt`
- `tests/parser_test.cpp`
- `libs/irc-proto/CMakeLists.txt`
- `libs/irc-proto/include/irc/proto/message.hpp`
- `libs/irc-proto/src/message.cpp`

Files this slice must not edit:

- `scripts/verify.sh`
- `AGENTS.md`
- `loop/LOOP.md`
- `tests/hello_test.cpp`

## Commit sequence

1. Commit `slices/001-parser.md`, `tests/CMakeLists.txt`, and `tests/parser_test.cpp` first so the build fails before implementation.
2. Commit `libs/irc-proto/CMakeLists.txt`, `libs/irc-proto/include/irc/proto/message.hpp`, and `libs/irc-proto/src/message.cpp`.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/001-parser` on branch `slice/001-parser`.
