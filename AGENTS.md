# Project rules

Console IRC client in C++23 (macOS + Linux), BitchX look and feel.
Agent-loop development: see `loop/LOOP.md`.

## Discipline
- Work in small vertical slices (`slices/`). One slice = one worktree = one PR.
- TDD: failing test first, then minimal code, then refactor.
- A slice's acceptance tests are committed BEFORE the implementation and are
  not edited during the slice without human approval.
- No slice is "done" without `./scripts/verify.sh` green and evidence pasted
  in the PR (command output, not claims).
- Max 5 attempts per slice; if the same error repeats 3 times, stop and escalate.
- Small, ordered commits. Never mix refactor with feature.

## Architecture
- `libs/irc-proto`: protocol parser/serializer. No IO, no TUI. Pure.
- `libs/irc-core`: client state (channels, users, buffers). No IO.
- `libs/irc-tui`: FTXUI/ncurses rendering. Paints state only, never decides.
- `apps/irc-app`: binary; network (Asio), config, glue.
- Dependencies point down only: app -> tui/core -> proto. Never upward.
- No raw owning pointers: RAII and smart pointers everywhere.
- Anything touching the network is tested against the fake server,
  never against a real network.

## Gates (ub-mode discipline, C++ tools)
- CRAP < 10 per function (lizard + coverage), duplication < 0.8 (jscpd),
  mutants killed in touched code (Mull).
