# 007 Nick list, topic, and basic channel modes

## Goal

Track per-channel nick lists (with `@` operator and `+` voice prefixes), topics, and basic channel modes (`+i`, `+m`, `+n`, `+p`, `+s`, `+t`, `+k`, `+l`, `+o`, `+v`) in pure `libs/irc-core`, add `/topic`, `/mode`, `/nick`, and `/names` commands, project channel metadata through `apps/irc-app`, and render the topic bar, status-bar modes, and nicklist pane in `libs/irc-tui`.

## Architecture and data shape

`libs/irc-core` owns `ChannelMember`, `ChannelState`, mode application, and nick/topic event handling with zero IO. `libs/irc-tui` renders optional topic, channel modes, and nicklist bands while preserving exact slice 005 rendering when those fields are empty. `apps/irc-app` publishes `ChannelState` snapshots and wires them into `IrcClient::viewState()`.

1. Channel metadata model in `libs/irc-core` (`libs/irc-core/include/irc/core/channel.hpp`, `libs/irc-core/src/channel.cpp`) in namespace `irc::core`:
   - `struct ChannelMember { std::string nick; bool isOp = false; bool isVoice = false; bool operator==(const ChannelMember &) const = default; };`
   - `[[nodiscard]] std::string formatMember(const ChannelMember &member)` returns `"@" + nick` when `isOp`, `"+" + nick` when `isVoice` and not `isOp`, or `nick`.
   - `struct ChannelState { std::string name; std::string topic; std::string modes; std::vector<ChannelMember> members; bool operator==(const ChannelState &) const = default; };`
   - `class Channel` manages one channel's state:
     - `applyNames(std::string_view namesList, bool resetExisting)` parses space-separated `@nick`, `+nick`, and `nick` tokens, updating or replacing members.
     - `addMember(std::string_view nick)`, `removeMember(std::string_view nick)` (returns `bool` if removed), `renameMember(std::string_view oldNick, std::string_view newNick)` (returns `bool` if renamed, preserving `isOp` and `isVoice`).
     - `setTopic(std::string_view topic)`.
     - `applyModeChanges(std::string_view modeSpec, const std::vector<std::string> &args)` applies `+`/`-` flags (`i`, `m`, `n`, `p`, `s`, `t`, `k`, `l`) into a sorted mode set and toggles `isOp` (`o`) and `isVoice` (`v`) on named members while consuming mode arguments (`o`, `v`, `b`, `k`, `+l`).
     - `snapshot() const` returns `ChannelState` with `modes` formatted canonically (`""` if empty, or `"+"` followed by sorted mode chars such as `"+nt"`) and `members` sorted ops first, then voiced, then regular, ASCII case-insensitively within each group.
     - `formattedNicks() const` returns `formatMember` applied to `snapshot().members`.

2. Command parser extensions in `libs/irc-core` (`libs/irc-core/include/irc/core/command.hpp`, `libs/irc-core/src/command.cpp`):
   - Add `TopicCommand { std::optional<std::string> text; }`, `ModeCommand { std::optional<std::string> target; std::string modeSpec; std::vector<std::string> args; }`, `NickCommand { std::string nick; }`, and `NamesCommand { std::optional<std::string> channel; }` to `UserCommand`.
   - `/topic` queries active channel topic; `/topic <text>` sets active channel topic.
   - `/mode <modeSpec> [args...]` targets active channel when first token starts with `+` or `-`; `/mode <target> <modeSpec> [args...]` targets `<target>`; missing modeSpec returns `InputError::MissingArgument`.
   - `/nick <newNick>` sets nick; missing arg returns `InputError::MissingArgument`.
   - `/names [channel]` queries names for `channel` or active channel.

3. Session extensions in `libs/irc-core` (`libs/irc-core/include/irc/core/session.hpp`, `libs/irc-core/src/session.cpp`):
   - Inbound `onMessage()` additions:
     - `353` (`RPL_NAMREPLY`): updates channel members (replacing previous list on first `353` of a batch, appending on subsequent `353` chunks until `366`).
     - `366` (`RPL_ENDOFNAMES`): closes the active `353` batch for that channel.
     - `332` (`RPL_TOPIC`): stores topic on channel and appends `*** Topic for <channel>: <topic>` (`EntryKind::System`) to channel buffer.
     - `331` (`RPL_NOTOPIC`): clears topic on channel and appends `*** No topic is set for <channel>` to channel buffer.
     - `TOPIC`: updates channel topic (empty clears) and appends `*** <sender> changed topic of <channel> to: <topic>` or `*** <sender> cleared topic of <channel>` to channel buffer.
     - `MODE` and `324` (`RPL_CHANNELMODEIS`): applies channel mode changes via `Channel::applyModeChanges`; for `MODE`, appends `*** <sender> sets mode <spec> [args...] on <channel>` to channel buffer.
     - `JOIN`: adds `sender` to channel member list (alongside existing window and buffer handling).
     - `PART`: removes `sender` from channel member list; on self `PART`, removes the channel state.
     - `NICK`: updates `identity_.nick` on self rename, renames member across every joined channel where present, and appends `*** <old> is now known as <new>` to each affected channel buffer.
     - `QUIT`: removes quitting nick from every joined channel where present and appends `*** <nick> has quit (<reason>)` or `*** <nick> has quit` to each affected channel buffer.
     - `KICK`: removes kicked nick from channel, appends `*** <kicked> was kicked from <channel> by <sender> (<reason>)` (or without reason), and on self kick removes channel from joined channels and windows.
   - Outbound methods and observers on `Session`:
     - `[[nodiscard]] std::optional<ChannelState> channelState(std::string_view channel) const`.
     - `[[nodiscard]] std::map<std::string, ChannelState> channelStates() const`.
     - `executeInput()` supports `/topic`, `/mode`, `/nick`, and `/names`, emitting `TOPIC`, `MODE`, `NICK`, and `NAMES` wire messages.

4. TUI rendering extensions in `libs/irc-tui` (`libs/irc-tui/include/irc/tui/view.hpp`, `libs/irc-tui/src/view.cpp`):
   - Extend `ViewState` with default-empty optional fields so all existing callers and slice 005 snapshots stay byte-for-byte identical:
     - `std::string topic;`
     - `std::string channelModes;`
     - `std::vector<std::string> nicks;`
   - Topic bar: when `!topic.empty()` and `viewport.height >= 4`, render row 0 as `<target>: <topic>` on a full-width blue header bar (`Color::Blue`, bold cyan `<target>:` + white `<topic>`), reducing message pane height to `height - 3`.
   - Status bar: when `!channelModes.empty()`, render `[<window>:<target>(<modes>)]` instead of `[<window>:<target>]`.
   - Nicklist sidebar: when `!nicks.empty()` and `viewport.width >= 40`, split the message area horizontally into the message pane on the left and a 16-column right sidebar separated by a 1-column cyan `|` divider, showing sorted `@`/`+`/regular nicks clipped to sidebar width. On narrow viewports (`width < 40`), hide the sidebar so the message pane keeps full width.

5. Client extensions in `apps/irc-app` (`apps/irc-app/include/irc/app/client.hpp`, `apps/irc-app/src/client.cpp`):
   - `[[nodiscard]] std::optional<irc::core::ChannelState> channelState(std::string_view channel) const` returns a thread-safe snapshot of `ChannelState`.
   - `publishSnapshot()` includes `channelStates_` under `mutex_`.
   - `viewState(clockText, inputText)` populates `topic`, `channelModes`, and `nicks` from the active window's `ChannelState` when present.

## Observable acceptance criteria

1. `Channel` parses `353` name lists with `@`, `+`, and bare nicks, sorts members ops first then voiced then regular case-insensitively, applies multi-flag `+nt`, `+o`/`-o`, `+v`/`-v`, `+k`/`-k`, `+l`/`-l` mode strings without argument desync, and handles add/remove/rename cleanly.
2. `parseUserCommand` parses `/topic` (query and set), `/mode` (active channel and explicit target with args), `/nick`, and `/names`, and returns `MissingArgument` on missing required parameters.
3. Pure `Session` unit tests verify `353` (including multi-chunk `353` + `366`), `332`, `331`, `TOPIC`, `MODE`, `324`, `NICK`, `QUIT`, `KICK` (other user and self kick), and `/topic`, `/mode`, `/nick`, `/names` outbound messages.
4. `irc::tui::renderToString` renders the topic bar on row 0, `[2:#jak(+nt)]` on the status bar, and the `|`-separated right-hand nicklist sidebar with `@alice`, `+bob`, `carol` on an `80x8` viewport, hides the sidebar cleanly on a narrow `30x8` viewport, and keeps all slice 005 golden snapshots unchanged when `topic`, `channelModes`, and `nicks` are empty.
5. Against `FakeIrcServer`, `IrcClient` joins `#jak`, receives `332` topic, `353`/`366` names, `324` modes, `MODE +o bob`, `TOPIC`, `NICK`, and `QUIT`, executes `/topic`, `/mode`, `/nick`, and `/names`, exposes accurate `channelState("#jak")`, and projects topic, modes, and nicklist into `IrcClient::viewState()` rendered via `irc::tui::renderToString`.
6. `libs/irc-core` remains pure with zero IO, Asio, or thread headers; `libs/irc-tui/include/irc/tui/view.hpp` hides `<ftxui/...>`.
7. `libs/irc-proto`, `apps/irc-app/src/main.cpp`, `vcpkg.json`, and `scripts/verify.sh` remain untouched.
8. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/007-nicklist-topic.md`, `tests/nicklist_topic_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on the missing `Channel`, session handlers, and TUI fields. Do not edit `tests/nicklist_topic_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/007-nicklist-topic.md`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/channel.hpp`
- `libs/irc-core/src/channel.cpp`
- `libs/irc-core/include/irc/core/command.hpp`
- `libs/irc-core/src/command.cpp`
- `libs/irc-core/include/irc/core/session.hpp`
- `libs/irc-core/src/session.cpp`
- `libs/irc-tui/include/irc/tui/view.hpp`
- `libs/irc-tui/src/view.cpp`
- `apps/irc-app/include/irc/app/client.hpp`
- `apps/irc-app/src/client.cpp`
- `tests/CMakeLists.txt`
- `tests/nicklist_topic_test.cpp`

Files this slice must not edit:

- `scripts/verify.sh`
- `AGENTS.md`
- `loop/LOOP.md`
- `vcpkg.json`
- `libs/irc-proto/*`
- `apps/irc-app/src/main.cpp`
- `tests/hello_test.cpp`
- `tests/parser_test.cpp`
- `tests/fake_server_test.cpp`
- `tests/connect_test.cpp`
- `tests/join_privmsg_test.cpp`
- `tests/tui_skeleton_test.cpp`
- `tests/windows_test.cpp`
- `tests/support/*`

## Commit sequence

1. Commit `slices/007-nicklist-topic.md`, `tests/CMakeLists.txt`, and `tests/nicklist_topic_test.cpp` first so acceptance tests fail before implementation.
2. Commit `libs/irc-core`, `libs/irc-tui`, and `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/007-nicklist-topic` on branch `slice/007-nicklist-topic`.
