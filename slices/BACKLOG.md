# Backlog de slices (en orden)

1. 001-parser: parsear una línea IRC (tags, prefix, command, params, trailing)
   con tests de tabla + proptest de round-trip. Sin red, sin TUI.
2. 002-fake-server: servidor IRC falso en tests (TCP local, guion de líneas)
   que sirva de harness para todo lo demás.
3. 003-connect: conectar, NICK/USER, responder PING con PONG, contra fake-server.
4. 004-join-privmsg: JOIN, recibir PRIVMSG y mostrarlo en un buffer de texto.
5. 005-tui-skeleton: ratatui: ventana principal, línea de estado estilo BitchX,
   input. Snapshot tests del render a string.
6. 006-windows: múltiples ventanas/canales, /window, /join, /part, /msg, /quit.
7. 007-nicklist-topic: lista de nicks, topic, modos básicos.
8. 008-tls-sasl: TLS (OpenSSL vía Asio) + SASL PLAIN.
9. 009-config-themes: config TOML (toml++), colores/tema BitchX, scrollback.
10. 010-ctcp-dcc: CTCP VERSION/ACTION; DCC queda fuera hasta decidirlo.

Cada slice se detalla en su propio archivo antes de empezar:
objetivo, criterios de aceptación observables, tests que lo prueban,
archivos que puede tocar, presupuesto de intentos.
