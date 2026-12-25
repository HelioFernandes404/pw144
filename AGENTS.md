# AGENTS.md — The Classic Games

External white-box automation for The Classic server's Perfect World 1.4.4 Client
(`ELEMENTCLIENT.EXE` build 2457, PE32, base `0x400000`, Wine). Code, docs, logs and commits in
English (ADR 0002); game data stays PT-BR. Vocabulary: [GLOSSARY.md](GLOSSARY.md).
Which AI model does which work (review: Codex; reverse engineering: DeepSeek): [HARNESS_ENGINEERING.md](HARNESS_ENGINEERING.md).
Playing or levelling a character: skill `play-account` (`.claude/skills/play-account/SKILL.md`); state of each one: `docs/accounts/`; the two WBs: [docs/wb-operations.md](docs/wb-operations.md).

Two lines of work at once: fronts A and B, one folder, branch and session each, opened with `scripts/front` ([docs/fronts.md](docs/fronts.md)).
Never develop in the `master` folder.

## Map

| Path | What |
|---|---|
| `core/` | C++ (CMake): `platform/`, `game/`, `features/`, `observability/`, `config/`, `apps/{daemon,cli,codegen}`, `inject/`, `tests/` |
| `core/apps/daemon/` | One file per responsibility: `daemon.cpp` wires and loops; `world` (memory read per tick), `control_server` (socket), `ai_hub` (solver + advisor AIs), `client_control`, `daemon_bus` (Incidents), `hazard_store`, `trip_planner` (route searches on their own threads: never search inside a tick), `tick_watch` (stalled ticks, SIGTERM); one `Activity` per mode: `gather_activity`, `level_activity` (Auto Farm/Quest), `tk_activity`, sharing `level_kit` (data, Navigator, Auto Farm); `job_desk` + `job_actions` + `job_lessons`: Jobs asked for by command, `character_queries`: read-only answers, `world_facts`: names and map coordinates |
| `core/apps/daemon/commands/` | Socket commands every mode has, one file per domain (map, market, booth, debug); a new one is a table entry. An activity's own commands stay in its `handle` |
| `core/apps/cli/` | `main.cpp`: table of one-request commands; flows of their own in `*_command(s).cpp` |
| `core/features/` | Engines (`farm`, `questing`, `tk`, `gathering`, `navigator`) decide the phase; their parts own state and config: `farm/` (rotation, survival, looter, patrol, hunting_area, stat_points, escape), `quest/` (rules: pure; refusals, hunt_tracker, active_tasks + user_watch: `[quest] active_only`; errand: one Task by name; watch: what changed; planner: `quest suggest`; explain: `quest why`), `guided_trip` (`tcg go`), `npc_visit` (go to an NPC and ask one service: `tcg npc buy`, `tcg skill learn`), `lessons` (what may be learned), `flight` + `teleport_trip` (Navigator), `npc_service` (hello, service, retry: Quest and TK) |
| `ai/` | TypeScript (pnpm): `packages/shared` (generated event types, socket client), `packages/captcha` (Challenge solver, Agent SDK) |
| `payload/` | Payload: `version.dll` proxy (MinGW i686), native calls on the UI thread — `scripts/build-payload` |
| `bridge/` | Interim Lua Bridge (thin executor; `executor = "bridge"`) until the Payload passes its live smoke |
| `re/` | Knowledge base: `symbols.toml` (source of `offsets.h`), `notes/`, `dumps/` |
| `knowledge/` | Knowledge Tree: what the user said and play showed (classes, quests, items, places, market, rules, general); strict TOML, docs/knowledge.md. Read it with `tcg know` before planning a quest, purchase or trip, and add what you learn |
| `config/accounts/N.toml` | Account profile (strictly validated) |
| `config/names.toml` | Names of the Accounts, as written, spoken and misheard ("LWB" = heliowb = 1, "LWB God" = heliowbgod = 3): use it to read voice transcripts; `tcg --account NAME` takes them |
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
  login server list. `scripts/shot` (user, 2026-12-23) pictures the Clients for an agent or
  the user to look at; nothing the bot does may depend on it.
- `features/` never uses raw addresses (only generated `offsets.h`); `ai/` never reads memory.
- Every RE discovery goes to `re/symbols.toml` + `re/notes/` in the same commit, with a test.
  Notes mark each claim's source (decomp/asm/runtime/inferred); an inferred claim stays `hypothesis`.
- Interactive RE: the `ghidra` MCP tools when `scripts/re-serve` is up; batch, tests and
  `apply_symbols.py`: `scripts/re`. A name set in Ghidra is not a discovery until it is in `symbols.toml`.
- Functions stay under 100 lines (clang-tidy `readability-function-size`): add a part, do not grow an engine.
- Events are declared once in `core/observability/events.toml`; never emit undeclared ones.
- One Client per Account copy and logs folder. Credentials: `secret-tool lookup app theclassicpw campo usuario|senha`.
- Ask the user before `sudo` or changing `kernel.yama.ptrace_scope`.
- Conventional Commits in English (+ `re:` type); SemVer 0.x; one branch per front (`a/<topic>`, `b/<topic>`).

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
build/core/tcg quest list | accept ID | deliver ID [--choice N] | do ID | goto ID | only ID[,ID] | choose ID N   # Jobs: docs/protocol/socket.md
build/core/tcg go X,Z | go npc ID|NAME [--fly|--walk|--teleport]   # map coordinates; tcg job | watch [--timeout 50] | stop
build/core/tcg char | equip SLOT|ITEM | quest rewards ID | teleport list | teleport to NAME|INDEX [--dry-run]
build/core/tcg quest suggest [--minutes 60] | quest why ID | npc list | npc shop NPC | mobs [--near M]
build/core/tcg world-obstacles                         # buildings and rocks of the map ([world] obstacles = true)
build/core/tcg itinerary FROM GOAL... [--stones X,Z;X,Z] # world coordinates: seconds of each way (horse, wings, feet, stone), offline
build/core/tcg probe X,Y,Z [X,Y,Z ...]                  # world coordinates: every floor at each point, metres to the first wall from the first point
build/core/tcg party [state] | invite ID | accept --from ID | leave   # accepts only that player's invite
build/core/tcg skill list [--all] | skill learn ID|NAME | skill learn --all   # at the class trainer; --dry-run shows the cost
build/core/tcg pet hatch [SLOT|ITEM] [--dry-run]                   # the egg of the bag, at the nearest pet NPC
build/core/tcg use SLOT|ITEM | points --int N .. | npc buy NPC --item ITEM [--count N] | kill ID|NAME [--count N]   # all with --dry-run
build/core/tcg run [status] | why [ID] | pause | resume | skip [ID] | later [ID] | next ID [--alone]   # the quest runner, while it plays; both of a pair: docs/protocol/runner.md
build/core/tcg quest-start | quest-stop | quests                    # Auto Quest (level mode); active/finished tasks
build/core/tcg tk-start | tk-stop                                  # TK (mode = "tk"; docs/design/phase-0.8-tk.md)
scripts/shot 1 3                                       # picture of the Clients + radar and distance (monitoring only)
scripts/wb-restart [--runners]                         # the only way to restart the two WBs: both stop close to each other, back only in a party and close (user rule)
scripts/panel 1 3                                      # web page to follow the characters: http://127.0.0.1:8144 (read-only, this computer only)
build/core/tcg market --item TID[,TID...] [--buying] [--top N]   # shop search, best price first
scripts/route-report --account 2 [--hours 24]          # Route analysis from the event logs: summary + runs/account-N/route.db
build/core/tcg know [WORDS...] [--json]                # Knowledge Tree, offline: before planning a quest, purchase or trip
build/core/tcg know add BRANCH/FILE/ENTRY --text T --source user|live|game-data|inferred --names A,B   # after learning something
scripts/re-serve                                       # Ghidra MCP server (.mcp.json "ghidra"); re/ghidra/README.md
scripts/re re/ghidra/apply_symbols.py --write          # symbols.toml names into the Ghidra project
```

The Daemon launches the Client itself (subreaper), so `/proc/<pid>/mem` is readable with
`ptrace_scope=1`. When it ends it leaves the game by the exit window, so the user's settings are saved
(`re/notes/client-exit.md`); `--keep-client` leaves the game open. It starts `ai/packages/captcha` and restarts it if it dies.

## Check

`scripts/check` (format, -Werror build, clang-tidy, Catch2, luacheck, tsc/ESLint/Prettier/Vitest);
`scripts/install-hooks` makes `scripts/check --fast` a blocking pre-commit hook.

## Memory map

Authoritative: `re/symbols.toml` (only `status = "confirmed"` reaches code) and `re/notes/`
(object graph, Mine table, action manager, navigator MoveTo, Pickup arity, Challenge, session
markers, map Mine list, host vitals/inventory, native calls). Read pointers fresh every session; validate vtables before trusting an object.
