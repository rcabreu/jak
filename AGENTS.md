# Reglas del proyecto

Cliente IRC de consola en C++23 (macOS + Linux), aspecto BitchX.
Desarrollo por loop de agentes: ver `loop/LOOP.md`.

## Disciplina
- Trabaja en slices verticales pequeños (`slices/`). Un slice = un worktree = un PR.
- TDD: primero el test que falla, luego el código mínimo, luego refactor.
- Los tests de aceptación de un slice se commitean ANTES que la implementación
  y no se editan durante el slice sin aprobación humana.
- Ningún slice está "done" sin `./scripts/verify.sh` en verde y evidencia pegada
  en el PR (salida de comandos, no afirmaciones).
- Máximo 5 intentos por slice; si el mismo error se repite 3 veces, para y escala.
- Commits pequeños y ordenados. No mezclar refactor con feature.

## Arquitectura
- `libs/irc-proto`: parser/serializer del protocolo. Sin IO, sin TUI. Puro.
- `libs/irc-core`: estado del cliente (canales, usuarios, buffers). Sin IO.
- `libs/irc-tui`: render FTXUI/ncurses. Solo pinta estado, no decide.
- `apps/irc-app`: binario; red (Asio), config, pegamento.
- Dependencias solo hacia abajo: app -> tui/core -> proto. Nunca al revés.

## Gates (ub-mode)
- CRAP < 10 por función (crapper), duplicación < 0.8 (dryer),
  mutantes muertos en el código tocado (Mull).
