# jak

`jak` is a console IRC client for macOS and Linux with a classic BitchX look and feel. It runs as a single self-contained terminal application with TLS, SASL PLAIN authentication, multi-window navigation, and unified TOML configuration.

## Screenshots

### Channel view with topic bar, `/list`, `/whois`, and scrollable user list

![jak channel view on UnderNet](docs/jak-sc2.jpg)

### Startup banner and server status window

![jak startup banner and status window](docs/jak-sc1.jpg)

## Installation

### Homebrew (macOS arm64, Linux x86_64, Linux arm64)

```bash
brew install rcabreu/tap/jak
```

Or tap first and install:

```bash
brew tap rcabreu/tap
brew install jak
```

### Prebuilt binaries (macOS and Linux)

Download the archive for your platform (`jak-0.1.0-macos-arm64.tar.gz`, `jak-0.1.0-linux-x86_64.tar.gz`, or `jak-0.1.0-linux-arm64.tar.gz`) from [GitHub Releases](https://github.com/rcabreu/jak/releases):

```bash
# Example (replace with your platform archive)
tar -xzf jak-0.1.0-linux-x86_64.tar.gz
./jak --version
```

### Build from source (macOS and Linux)

Requires a C++23 compiler, CMake 3.23+, Ninja, and [vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set:

```bash
cmake --preset dev
cmake --build --preset dev
./build/dev/apps/irc-app/irc-app --version
```

## Quick start

Connect to an IRC network from the command line:

```bash
jak --host us.undernet.org --tls --nick YourNick --user yourident --join "#jak"
```

After the first successful connection, `jak` automatically saves your connection details to `~/.jakrc` if the file does not already exist. On future runs, launch `jak` with no arguments to reconnect automatically:

```bash
jak
```

## Features

- **BitchX-style terminal UI.** Full-screen terminal layout with a top topic bar, main message feed, right-hand channel user list, blue status bar, and input prompt. Includes three built-in themes (`bitchx`, `matrix`, `amber`) and 11 customizable color slots.
- **Colorful startup banners.** Ships with 8 multi-color BitchX-inspired `jak` ASCII art banners (`bitchx-chrome`, `inferno`, `synthwave`, `matrix-rain`, `ansi-blocks`, `toxic-acid`, `royal-gold`, `razor-crimson`). A random banner appears in the status window on every launch.
- **Nickname mention notifications.** Watches incoming channel messages for explicit mentions of your nickname (case-insensitive, whole-word matching) and displays an orange `[PING <channel>]` alert on the status bar for 5 seconds. When multiple pings arrive within an overlapping 5-second window, the first notification stays pinned until it expires.
- **Scrollable channel user list.** Lists channel members in a dedicated right-hand pane sorted by channel operators (`@`), voiced users (`+`), and regular users. Scroll the user list independently of the chat feed with `Ctrl+U` and `Ctrl+D`, with `^` and `v` markers indicating additional users above or below the visible list.
- **Window management and switching.** Separates server status, channels, and private-message queries into numbered windows (`1:status`, `2:#channel`, and so on). Jump directly with `Alt+1` through `Alt+9`, cycle with `Ctrl+N` and `Ctrl+P`, or switch by number or target name using `/window` (`/win`).
- **Scrollable message buffers.** Scroll back through up to 100,000 lines per window with `PageUp` and `PageDown`. A `[+N]` counter appears on the status bar whenever you are viewing older lines.
- **Native text selection and clipboard copy.** Keeps terminal mouse capture disabled by default so native drag-to-select works in your terminal emulator. Use `/copy [N]` to copy the last `N` lines of the active window directly to the clipboard (`pbcopy` on macOS, with OSC 52 fallback).
- **Unified TOML configuration (`~/.jakrc` and `--config`).** Uses one TOML format for both `~/.jakrc` and custom `--config` files. Auto-connects from `~/.jakrc` when present, creates `~/.jakrc` with `0600` permissions after your first connection when absent, and never overwrites an existing `~/.jakrc`.
- **TLS and SASL PLAIN.** Connects securely over TLS with peer certificate verification enabled by default, optional custom CA files and SNI hostnames, and SASL PLAIN authentication.
- **Connection liveness and status alerts.** Uses TCP keepalive and automatic `PING`/`PONG` liveness checks to detect silent drops, closes immediately on server `ERROR`, prints server notices and error replies into visible windows, and highlights `[disconnected]` in red on the status bar.
- **Full BitchX command suite.** Includes server switching, channel moderation, formatted `WHOIS`, channel `LIST`, `DNS` lookups, `AWAY`/`BACK`, `CTCP` (`/me`, `VERSION`, custom CTCP), tab nickname completion, and input history.

## Slash commands

Typing text without a leading `/` sends a message to the active channel or query window. Command names are case-insensitive.

### Connection and identity

| Command | Usage | Description |
| --- | --- | --- |
| `/server` | `/server <host> [port\|+port]`<br>`/server <host:port>`<br>`/server [ipv6]:+port` | Connect or switch to another IRC server. Prefix the port with `+` (for example `/server irc.libera.chat +6697`) to enable TLS. |
| `/disconnect` | `/disconnect [reason]` | Disconnect from the current server while keeping `jak` open. |
| `/quit` | `/quit [reason]` | Send `QUIT`, disconnect, and exit `jak`. |
| `/nick` | `/nick <new_nickname>` | Change your nickname. |
| `/away` | `/away [reason]` | Set your away status with an optional reason. Calling `/away` without a reason clears away status. |
| `/back` | `/back` | Clear your away status. |

### Windows, channels, and messaging

| Command | Usage | Description |
| --- | --- | --- |
| `/join` | `/join <#channel>` | Join a channel and switch to its window. |
| `/part` | `/part [#channel] [reason]` | Leave the specified channel or the active channel. |
| `/msg` | `/msg <target> <text>` | Send a private message to a user or channel, opening a query window for direct messages. |
| `/window`, `/win` | `/win <number\|name\|next\|prev>` | Switch to a window by number (`/win 2`), by target name (`/win #jak`), or step through windows with `next` and `prev`. |
| `/topic` | `/topic [new topic]` | View or update the active channel topic. |
| `/names` | `/names [#channel]` | Refresh the member list for a channel. |
| `/list` | `/list [filter]` | List channels on the server, optionally filtered by pattern or channel name. |
| `/me` | `/me <action>` | Send an action emote (`CTCP ACTION`) to the active window. |
| `/ctcp` | `/ctcp <target> <command> [params]` | Send a CTCP request (for example `/ctcp alice VERSION`). |

### Lookup and clipboard

| Command | Usage | Description |
| --- | --- | --- |
| `/whois`, `/wi` | `/whois [server] <nick>` | Look up a user and display formatted `WHOIS` details in the active window. |
| `/dns` | `/dns <nick\|hostname>` | Resolve a hostname or IP directly, or look up a user's host and resolve it. |
| `/copy` | `/copy [N]` | Copy the last `N` lines (default `1`, up to `1000`) from the active window to your clipboard. |

### Channel moderation

| Command | Usage | Description |
| --- | --- | --- |
| `/mode` | `/mode [target] <modes> [args...]` | Query or change channel or user modes. |
| `/kick` | `/kick [#channel] <nick> [reason]` | Kick a user from the active or specified channel. |
| `/ban` | `/ban [#channel] <nick\|mask>` | Ban a nickname (`nick!*@*`) or hostmask (`+b`). |
| `/kb` | `/kb [#channel] <nick> [reason]` | Ban and kick a user from the channel. |
| `/voice` | `/voice [#channel] <nick>` | Give voice (`+v`) to a user. |
| `/devoice` | `/devoice [#channel] <nick>` | Remove voice (`-v`) from a user. |

## Keybindings

| Key | Action |
| --- | --- |
| `PageUp` / `PageDown` | Scroll the active message pane up or down by 10 lines |
| `Ctrl+U` / `Ctrl+D` | Scroll the channel user list up or down by 5 users |
| `Ctrl+N` / `Ctrl+P` | Switch to the next or previous window |
| `Alt+1` .. `Alt+9` | Switch directly to window 1 through 9 |
| `Up` / `Down` | Browse previous or next command in input history |
| `Left` / `Right` / `Home` / `End` | Move the cursor within the input line |
| `Tab` | Complete a nickname in the active channel |
| `Mouse drag` | Select and copy text natively in your terminal |
| `Ctrl+C` | Disconnect and exit |

## Configuration

`jak` uses TOML for both `~/.jakrc` and `--config <path>`, applying settings in this order (lowest to highest priority):

1. Built-in defaults (`port = 6667`, or `6697` with TLS; `scrollback = 1000`; `theme = "bitchx"`)
2. `~/.jakrc`, if present
3. `--config <path>`, if passed on the command line
4. CLI flags

### Default `~/.jakrc`

When you connect for the first time without an existing `~/.jakrc`, `jak` creates one automatically:

```toml
[server]
host = "us.undernet.org"
port = 6697

[identity]
nick = "YourNick"
user = "yourident"
real_name = "Your Name"

[tls]
enabled = true
```

### Full TOML options

Any option supported by `--config` can also be placed directly in `~/.jakrc`:

```toml
[server]
host = "irc.libera.chat"
port = 6697
auto_join = ["#jak", "#cpp"]

[identity]
nick = "YourNick"
user = "yourident"
real_name = "Your Name"

[tls]
enabled = true
verify_peer = true
# ca_cert_file = "/path/to/ca.pem"
# server_name = "irc.libera.chat"

[sasl]
username = "YourNick"
password = "your-password"

[ui]
theme = "bitchx" # bitchx, matrix, or amber
scrollback = 5000

[ui.colors]
accent = "cyan_light"
bar_background = "blue"
```

Available `[ui.colors]` keys are `background`, `text`, `system_text`, `accent`, `sender`, `bar_background`, `bar_accent`, `bar_text`, `input_background`, `input_accent`, and `input_text`. Available color values are `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `gray_light`, `gray_dark`, `red_light`, `green_light`, `yellow_light`, `blue_light`, `magenta_light`, `cyan_light`, and `white`.

## CLI options

```text
Usage: jak [options]

Options:
  -c, --config <path>       Load TOML configuration file (layers over ~/.jakrc)
  -s, --host <host>         IRC server hostname
  -p, --port <port>         IRC server port (1-65535)
      --tls                 Enable TLS (defaults port to 6697)
      --no-verify-tls       Disable TLS peer certificate verification
      --ca-cert-file <path> Custom CA certificate file for TLS
      --server-name <name>  TLS SNI / certificate verification hostname
  -n, --nick <nick>         IRC nickname
      --user <user>         IRC username
      --real-name <name>    IRC real name
      --sasl-user <user>    SASL PLAIN username
      --sasl-pass <pass>    SASL PLAIN password
  -j, --join <channel>      Auto-join channel on connect (repeatable)
      --theme <name>        UI theme (bitchx, matrix, amber)
      --scrollback <lines>  Scrollback buffer limit (1-100000)
  -h, --help                Show this help text
  -v, --version             Show version information
```
