# AGENTS.md — The Classic Games

External white-box automation for The Classic server's Perfect World 1.4.4 Client
(`ELEMENTCLIENT.EXE` build 2457, PE32, base `0x400000`, Wine). Code, docs, logs and commits in
English (ADR 0002); game data stays PT-BR. Vocabulary: [GLOSSARY.md](GLOSSARY.md).

## Map

| Path | What |
|---|---|
| `core/` | C++ (CMake): `platform/`, `game/`, `features/`, `observability/`, `config/`, `apps/{daemon,cli,codegen}`, `inject/`, `tests/` |
| `core/apps/daemon/` | One file per responsibility: `daemon.cpp` wires and loops; `world` (memory read per tick), `control_server` (socket), `ai_hub` (solver + advisor AIs), `client_control`, `daemon_bus` (Incidents), `hazard_store`; one `Activity` per mode: `gather_activity`, `level_activity` (Auto Farm/Quest), `tk_activity`, sharing `level_kit` (data, Navigator, Auto Farm) |
| `core/apps/daemon/commands/` | Socket commands every mode has, one file per domain (map, market, booth, debug); a new one is a table entry. An activity's own commands stay in its `handle` |
| `core/apps/cli/` | `main.cpp`: table of one-request commands; flows of their own in `*_command(s).cpp` |
| `core/features/` | Engines (`farm`, `questing`, `tk`, `gathering`, `navigator`) decide the phase; their parts own state and config: `farm/` (rotation, survival, looter, hunting_area, stat_points, escape), `quest/` (rules: pure; refusals, hunt_tracker), `flight` + `teleport_trip` (Navigator), `npc_service` (hello, service, retry: Quest and TK) |
| `ai/` | TypeScript (pnpm): `packages/shared` (generated event types, socket client), `packages/captcha` (Challenge solver, Agent SDK) |
| `payload/` | Payload: `version.dll` proxy (MinGW i686), native calls on the UI thread — `scripts/build-payload` |
| `bridge/` | Interim Lua Bridge (thin executor; `executor = "bridge"`) until the Payload passes its live smoke |
| `re/` | Knowledge base: `symbols.toml` (source of `offsets.h`), `notes/`, `dumps/` |
| `config/accounts/N.toml` | Account profile (strictly validated) |
| `docs/` | `adr/`, `protocol/` (bridge, socket, payload), `observability/events.md` (generated) |
| `runs/account-N/` | events, snapshots, Incidents with full memory dumps (outside git) |
| `build/` | CMake build and per-Account Client copies `build/clients/account-N` (outside git) |

## Rules

- Never modify the original Client in `The Classic PW 1.4.4/` (exe SHA-256
  `d1a0a6b46dd2310a0ff42114ef79b4712aee27843acf4056fc663182ab3d791e`, `configs.pck` MD5
  `5418428e7a3940c3d6f60ddd7a2da367`). Copies: `tcg prepare-client --account N`.
- White-box only: memory reading and Client functions. No screen scraping/CV/OCR and no
  synthetic input, not even as fallback. Exceptions: the Challenge screenshot read by the AI
  (answer still goes through `SetItemText`/`OnCommand`), and the one "Escolher" click on the
  login server list.
- `features/` never uses raw addresses (only generated `offsets.h`); `ai/` never reads memory.
- Every RE discovery goes to `re/symbols.toml` + `re/notes/` in the same commit, with a test.
  Notes mark each claim's source (decomp/asm/runtime/inferred); an inferred claim stays `hypothesis`.
- Interactive RE: the `ghidra` MCP tools when `scripts/re-serve` is up; batch, tests and
  `apply_symbols.py`: `scripts/re`. A name set in Ghidra is not a discovery until it is in `symbols.toml`.
- Functions stay under 100 lines (clang-tidy `readability-function-size`): add a part, do not grow an engine.
- Events are declared once in `core/observability/events.toml`; never emit undeclared ones.
- One Client per Account copy and logs folder. Credentials: `secret-tool lookup app theclassicpw campo usuario|senha`.
- Ask the user before `sudo` or changing `kernel.yama.ptrace_scope`.
- Conventional Commits in English (+ `re:` type); SemVer 0.x; branch per phase.

## Run

```bash
cmake -S . -B build -G Ninja && ninja -C build        # C++ + generated headers/docs
(cd ai && pnpm install)
scripts/build-payload                                  # Payload DLL (needed for executor = "payload")
build/core/tcg prepare-client --account 1              # Client copy, patched + Bridge or Payload
build/core/tcgd --account 1 [--hours 24]               # Daemon: login, Route, Challenge, solver
build/core/tcgd --account 1 --observe                  # read-only attach to a running Client
build/core/tcg status | stats --hours 24 | relog | read-state --pid P | dump --pid P --out F
build/core/tcg route-seed --account 2                  # Route Memory from the event logs ([route] route_memory = true)
build/core/tcg world-obstacles                         # buildings and rocks of the map ([world] obstacles = true)
build/core/tcg route-stop | route-start | farm-start | farm-stop | map-mines | map-request | move-to --x X --z Z
build/core/tcg quest-start | quest-stop | quests                    # Auto Quest (level mode); active/finished tasks
build/core/tcg tk-start | tk-stop                                  # TK (mode = "tk"; docs/design/phase-0.8-tk.md)
build/core/tcg market --item TID[,TID...] [--buying] [--top N]   # shop search, best price first
scripts/route-report --account 2 [--hours 24]          # Route analysis from the event logs: summary + runs/account-N/route.db
scripts/re-serve                                       # Ghidra MCP server (.mcp.json "ghidra"); re/ghidra/README.md
scripts/re re/ghidra/apply_symbols.py --write          # symbols.toml names into the Ghidra project
```

The Daemon launches the Client itself (subreaper), so `/proc/<pid>/mem` is readable with
`ptrace_scope=1`. It starts `ai/packages/captcha` and restarts it if it dies.

## Check

`scripts/check` (format, -Werror build, clang-tidy, Catch2, luacheck, tsc/ESLint/Prettier/Vitest);
`scripts/install-hooks` makes `scripts/check --fast` a blocking pre-commit hook.

## Memory map

Authoritative: `re/symbols.toml` (only `status = "confirmed"` reaches code) and `re/notes/`
(object graph, Mine table, action manager, navigator MoveTo, Pickup arity, Challenge, session
markers, map Mine list, host vitals/inventory, native calls). Read pointers fresh every session; validate vtables before trusting an object.
