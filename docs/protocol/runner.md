# Quest runner orders (`tcg run`)

`scripts/quest-run` takes orders while it plays, on `runs/account-N/quest-run.sock` (mode 0600; one JSON object per
line, one answer per line). Code: `scripts/run_orders.py` (runner), `core/apps/cli/run_command.cpp` (`tcg run`).
The Daemon has its own socket ([socket.md](socket.md)) and knows nothing of these orders.

| Command | What it does |
|---|---|
| `tcg run [status]` | quest under way, phase, `paused`, `next`, `skipped`, `later` (seconds left) |
| `tcg run why` | the same, plus `held_in` (the calls the runner is in) and the last 12 log lines |
| `tcg run why ID` | the same, plus whether that quest was skipped or put off here, and the Daemon's `state` and `reasons` |
| `tcg run pause` / `resume` | stops between two quests, after the one under way; defends itself meanwhile |
| `tcg run skip [ID]` | leaves the quest under way, or the one named, for the rest of the run |
| `tcg run later [ID]` | the same for 30 minutes; it does not use up one of the quest's two tries |
| `tcg run next ID` | plays it after the one under way, in the queue or not; takes back a `skip` or `later` |

- The types are `run.status`, `run.why`, `run.pause`...; the quest goes in `task`. A mistake answers `{"type":"error","error"}`.
- An order that changes something goes to both runners of a pair, with the same quest: one alone would wait for
  the other. `--alone` sends it to this Account only. The answer has one entry per Account in `accounts`.
- The answer says that the order was noted. The runner carries it out at its next look at the game: before leaving a
  quest it ends the trip and kills what attacks it (35 s at most).
- `next` still respects level, class and the quests that must come before: until then it stays in `next`.
- The pause is the file `runs/account-N/quest-run.pause`, so a restart keeps it. The other orders end with the run.
