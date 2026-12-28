# Slice backlog (in order)

1. 001-parser: parse one IRC line (tags, prefix, command, params, trailing)
   with table tests + round-trip property tests. No network, no TUI.
2. 002-fake-server: fake IRC server for tests (local TCP, scripted lines)
   as the harness for everything else.
3. 003-connect: connect, NICK/USER, answer PING with PONG, against fake server.
4. 004-join-privmsg: JOIN, receive PRIVMSG, show it in a text buffer.
5. 005-tui-skeleton: FTXUI: main window, BitchX-style status line, input.
   Render-to-string snapshot tests.
6. 006-windows: multiple windows/channels, /window, /join, /part, /msg, /quit.
7. 007-nicklist-topic: nick list, topic, basic modes.
8. 008-tls-sasl: TLS (OpenSSL via Asio) + SASL PLAIN.
9. 009-config-themes: TOML config (toml++), BitchX colors/theme, scrollback.
10. 010-ctcp-dcc: CTCP VERSION/ACTION; DCC stays out until decided.
11. 011-interactive-app: interactive FTXUI terminal UI, key bindings, CLI flags,
    auto-join on 001, and runnable irc-app entrypoint.
12. 012-status-diagnostics: route server/AUTH notices, ERROR lines, server
    numerics (MOTD and 4xx/5xx), disconnect reasons, and local command errors
    to visible buffers.
13. 013-whois: /whois command (nick and server+nick) and formatted WHOIS reply
    numerics (311, 312, 313, 317, 318, 319, 330, 671) in the active window.
14. 014-text-copy: allow copying text from the terminal screen (disable FTXUI
    mouse capture so native terminal selection works, plus keyboard copy).
15. 015-nicklist-scroll: add scrollable channel user list (nicklist offset and
    keybindings).
16. 016-mention-alert: detect explicit nickname mentions and display a 5-second
    orange highlight of the pinged channel on the status bar (first-wins lock
    across overlapping pings).
17. 017-connection-liveness: enable OS TCP keepalive, add a pure client
    PING/PONG liveness watchdog, close transport immediately on server ERROR,
    surface disconnect/ERROR notices in the active window, and highlight
    [disconnected] in red on the status bar.

Each slice gets its own file before work starts: goal, observable
acceptance criteria, the tests that prove it, files it may touch,
attempt budget.
