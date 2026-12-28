# 016 Mention alert on status bar

## Goal

Detect explicit mentions of the user's nickname in incoming channel messages and temporarily highlight the pinged channel in orange on the status bar for 5 seconds, locking onto the first ping across overlapping time windows so concurrent or rapid mentions across channels do not overwrite the active alert.

## Architecture and data shape

`libs/irc-core` owns pure whole-word IRC nickname matching (`containsNickMention`), the deterministic timed first-wins state machine (`MentionTracker` with default 5-second duration and explicit `steady_clock::time_point` arguments), and channel mention emission from `Session` (`takeMentionChannel`). `libs/irc-tui` owns `ViewState::mentionChannel` and rendering the orange `[PING <channel>]` badge on the status bar in `renderStatusBar`. `apps/irc-app` owns wiring `MentionTracker` and an Asio `steady_timer` inside `IrcClient` so the UI redraws immediately on a new ping and automatically when the 5-second window expires.

1. Pure mention matching and first-wins tracker in `libs/irc-core` (`libs/irc-core/include/irc/core/mention.hpp`, `src/mention.cpp`, `include/irc/core/session.hpp`, `src/session.cpp`, `libs/irc-core/CMakeLists.txt`):
   - `[[nodiscard]] bool containsNickMention(std::string_view text, std::string_view nick)` performs case-insensitive ASCII whole-word matching bounded by non-IRC-nickname characters (letters, digits, `-`, and RFC 2812 specials `[ ] \ ` _ ^ { | }`).
   - `struct MentionAlert { std::string channel; std::chrono::steady_clock::time_point expiresAt{}; bool operator==(const MentionAlert &) const = default; };`
   - `class MentionTracker` with `static constexpr std::chrono::milliseconds defaultDuration{5000};`, `record(channel, now)` (returns `true` only when no active alert exists or the previous alert has expired, ignoring overlapping pings without replacing channel or extending expiry), `activeAlert(now)`, `activeChannel(now)`, `activeExpiresAt(now)`, `expireIfNeeded(now)`, and `clear()`.
   - `Session::handlePrivmsg` and `Session::handlePrivmsgCtcp` (for `ACTION`) detect explicit mentions in channel messages from other users and expose `[[nodiscard]] std::optional<std::string> takeMentionChannel()`.

2. Orange status-bar mention badge in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/view.hpp`, `src/view.cpp`):
   - Extend `ViewState` with `std::string mentionChannel{};`.
   - When `!state.mentionChannel.empty()`, render `[PING <channel>]` on the right side of the status bar with bold black text on an orange (`ftxui::Color::DarkOrange`, ANSI 256-color 208) background alongside any scrollback indicator `[+<N>]`.
   - When `state.mentionChannel.empty()`, status-bar output remains identical to existing rendering.

3. Live timer and redraw wiring in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `src/client.cpp`):
   - Extend `ConnectConfig` with `std::chrono::milliseconds mentionDuration = irc::core::MentionTracker::defaultDuration;`.
   - Add `[[nodiscard]] std::optional<std::string> activeMentionChannel() const;` to `IrcClient`.
   - On incoming lines in `IrcClient::Impl::handleIncomingLine`, drain `session_->takeMentionChannel()`, feed `mentionTracker_.record(channel, now)`, and when a new alert starts, arm an Asio `steady_timer` on `ioContext_` to expire the alert and invoke `publishSnapshot(true)` (triggering `terminal.requestRedraw()`).
   - Cancel the timer and clear the tracker on disconnect/shutdown; populate `ViewState::mentionChannel` only while `now < expiresAt`.

## Observable acceptance criteria

1. `containsNickMention` matches whole-word case-insensitive nicknames bounded by punctuation or whitespace and rejects partial matches inside longer IRC nicknames.
2. `MentionTracker` defaults to 5000ms, locks onto the first channel across overlapping pings without extending expiry, clears at `now >= expiresAt`, and accepts a new ping once the prior window expires.
3. `Session::takeMentionChannel` fires on incoming channel `PRIVMSG` and CTCP `ACTION` mentions, ignores self-messages and non-channel PMs, tracks nick changes via `NICK`, and preserves first-wins if multiple mentions arrive before draining.
4. `renderToString` and `renderToAnsi` display `[PING <channel>]` with an orange highlight background (`ftxui::Color::DarkOrange`) on the status bar (coexisting with `[+<N>]` scrollback) and leave output unchanged when `mentionChannel` is empty.
5. Against `FakeIrcServer`, `IrcClient` locks onto the first pinged channel across simultaneous pings in different channels, automatically clears the alert and fires the update callback when the timer expires, and accepts a subsequent ping after expiry.
6. `libs/irc-core` remains pure with zero IO or thread headers; `libs/irc-tui` public headers leak zero `<ftxui/...>`; `libs/irc-proto`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
7. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/016-mention-alert.md`, `tests/mention_alert_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `irc/core/mention.hpp`. Do not edit `tests/mention_alert_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/016-mention-alert.md`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/mention.hpp`
- `libs/irc-core/src/mention.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/include/irc/tui/view.hpp`
- `libs/irc-tui/src/view.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/mention_alert_test.cpp`

## Commit sequence

1. Commit `slices/016-mention-alert.md`, `tests/CMakeLists.txt`, and `tests/mention_alert_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/016-mention-alert` on branch `slice/016-mention-alert`.
