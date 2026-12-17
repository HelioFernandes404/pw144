# Bridge protocol v1 (Daemon ⇄ Lua Bridge)

Interim executor until the Payload (0.2). Files in the Client copy's `logs/` directory.
The Bridge holds no logic: it runs numbered commands with Client functions and reports.

## `bridge.cmd` — written by the Daemon (atomic rename)

```
v1
<seq>\t<epoch_s>\t<verb>\t<arg>...
```

- `seq` grows strictly (starts at the Daemon's wall-clock ms, so it survives Daemon restarts).
- The file keeps the last ≤16 unacknowledged commands; acknowledged ones are dropped.
- The Bridge runs each `seq` once, in order, **one per Tick** (SetItemText and OnCommand must
  not run in the same frame), and drops commands older than 10 s.
- On Client start the Bridge marks every command already in the file as done.

| verb | args | Client call |
|---|---|---|
| `moveto` | x, z, y | `PlayerAPI.MoveTo(x, z, y)` (navigator patch, re/notes/navigator-moveto.md) |
| `gather` | mine id (signed 32-bit) | `PlayerAPI.Pickup(id, 1)` (pickup_arity patch) |
| `stop` | — | `DlgApi.OnCommand("Win_AutoMove", "Stop")` |
| `settext` | dialog, item, text | `DlgApi.SetItemText` |
| `command` | dialog, command | `DlgApi.OnCommand` |

## `bridge.state` — written by the Bridge every 0.5 s (not atomic)

```
v1\t<epoch_s>\t<challenge_visible 0|1>\t<last_seq>\t<last_error>
```

The Daemon treats the Bridge as dead when `epoch_s` is older than 5 s, keeps the last good
parse across partial writes, and relogs when the Bridge is silent for `bridge_stale_s`.
