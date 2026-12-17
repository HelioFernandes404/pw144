# Cutover from 0.0.1 (Python) to 0.1/0.2 (C++ Daemon)

Needed once, by a human, because it stops the running 0.0.1 session.

```bash
# 1. stop the 0.0.1 stack (supervisor first, so it does not relog)
pkill -f "vigia.py --conta 1"; pkill -f "captchamina.py --conta 1"; pkill -f "nos.py --conta 1"
pkill -x ELEMENTCLIENT.E

# 2. bring the main checkout to the phase branch (fast-forward)
cd "/home/helio/The Classic Games"
git merge --ff-only phase-0.2          # or phase-0.1 for the Bridge-only release

# 3. build
cmake -S . -B build -G Ninja && ninja -C build
(cd ai && pnpm install)
scripts/build-payload
scripts/install-hooks

# 4. Client copy + Daemon (Lua Bridge executor first)
build/core/tcg prepare-client --account 1        # creates build/clients/account-1
build/core/tcgd --account 1 --hours 24           # foreground; or run under tmux/systemd --user
build/core/tcg status ; build/core/tcg stats --hours 1
tail -f runs/account-1/events-$(date -u +%F).jsonl
```

Smoke checklist (tag `v0.1.0` when all pass):
- `session.in_world` within ~1 min; `tcg status` shows `memory_ok: true`, `executor_alive: true`.
- `gathering.started` → `gathering.gathered` within a few minutes; laps advance.
- A Challenge: `challenge.opened` → `answer_read` → `answered` → `closed` with `solved`.
- `tcg relog` → `session.disconnected` (requested) → `session.restored`.

Payload (tag `v0.2.0` when the same checklist passes):
```bash
sed -i 's/^executor = "bridge"/executor = "payload"/' config/accounts/1.toml
# stop tcgd (Ctrl-C), then:
build/core/tcg prepare-client --account 1 && build/core/tcgd --account 1 --hours 24
```
If anything misbehaves, switch back to `executor = "bridge"` and prepare again; Incidents with
full memory dumps are in `runs/account-1/incidents/`. Then the Lua Bridge can be deleted.
