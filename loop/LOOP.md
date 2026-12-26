# The loop

Trigger -> take next slice from `slices/BACKLOG.md` -> maker agent
implements in its worktree -> mechanical checker (`scripts/verify.sh`) ->
on failure, the concrete error goes back to the maker (max 5 attempts) ->
on success, reviewer agent (fresh context, read-only) reviews the diff ->
human approves and merges -> update state in `loop/STATE.md`.

## Roles
- Maker: implements one slice. Never judges its own work.
- Checker: deterministic scripts. The referee; not edited during a slice.
- Reviewer: another agent/model, fresh context, no edit permission.
- Human: approves slices, unblocks, merges. Does not write loop code.

## Stop rules
- 5 failed attempts on a slice -> escalate with a report of what was tried.
- Same error 3 times -> escalate (the premise is probably wrong).
- Token/time budget per slice, defined in the slice file.
- Nothing merges without green verify + review + human approval.
