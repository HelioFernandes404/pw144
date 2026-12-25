# Changelog

All notable changes. Format: Keep a Changelog; versions: SemVer 0.x.

## [Unreleased]

### Added
- `tcg run`: orders to the quest runner while it plays, to both runners of a pair: `status`, `why`, `pause`, `resume`, `skip`, `later`,
  `next` (`docs/protocol/runner.md`).
- Fixed: `quest-run` on foot talks to an NPC from the first place it touches within 5.5 m, and goes round it only when refused; it spent about
  100 s walking round one that answered from there all along.
- Added: `quest-run` does the Pedra Doida of the level (Alicia Moon), buying its five jades at the player shops for at most 3,500 gold.
- Added: `quest-run --walk` flies to an island in the sky and down from it when a flyer is worn; everywhere else it rides.
- Fixed: a landing on an island in the sky counts as one; the Daemon waited for the terrain's height and lost the place.
- Fixed: `wb-restart` refuses an option it does not know; `--help` began a real restart.
- Added: `quest-run --walk` pays the city teleporters when near and cheap, and keeps the stones for the rest.
- Changed: the jades of the Pedra Doida have no gold limit but what the character has.
- Added: Payload verb `taskfinish`: finishes a task that needs no NPC, with the reward chosen.
- Added: `quest-run` spends the wait of a waiting step (Pedra Doida: 10 minutes) on another quest.
- Fixed: the Navigator marks a wall it goes to and fro before the second time it stops closing in, instead of re-planning for ever.
- Fixed: on foot `quest-run` leaves out quests whose giver is on an island in the sky, and obeys `tcg run` while the Daemon searches for a way.
- Fixed: `knowledge.cpp` took the system's toml++ instead of the project's; with 3.5 installed, reading any TOML aborted.
- `tcg refuel` (stones into the flyer worn); Payload verb `flyfuel`.
- Route: leaves and avoids a player who attacks (`flee_players`, events `route.player_attack`, `route.player_avoided`); the same one again, or a
  death by them: 10 min in a safe zone (`route.hide`, `route.hide_ended`).
- Route: accelerated flight on long legs (`rush_min_m`, off by default; Payload verb `rush`, event `route.rush`).
- Route: a Mine with a monster that cancels gathers living within 16 m costs more in the choice, by how its visits ended; it also leaves when HP
  is under 1.5 times the last hit. `route-report` names the monsters. Fixed: a cancel whose hit was read later (HP comes once a second) was missed.
- Route: the order of priority at a Mine is one pure function (`docs/design/route-decisions.md`), tested in every situation, and
  random worlds test the engine. Fixed on the way: HP lost during a Challenge taken for a hit, a descent at low HP after it, a hit after the
  gather's end taken for a cancel, the patrol going straight back to a Mine it had left, an unreadable Mine table taken for a gathered Mine,
  neighbours of a guarded Mine preferred to a wait, no end to `hit_on_the_way` on one Mine.
- `[route] watch_monsters` (off by default): leaves before the hit when a monster at the Mine targets the character, and
  gives the Mine up; `route.evade` has home. The mob book (`runs/account-N/mob-book.json`) learns which kinds cancel a gather: hits of the
  others are borne to the end; event `route.mob_hit`.
- Fixed after a review of the Route (each with a test): struck by a player while waiting it stayed there; a pause or a lost map list ended the climb
  away from monsters; an unreadable Mine table counted as a gathered Mine; the fatal hit was missing from `route.visit`; the search for a way round
  ran on level ground too; `route-seed` could save half a memory; a cut `.pck` was read past its end; `booth-buy` checks the booth is still the same.
- Route: a gather left while it runs is ended on the server first (Payload verb `cancelgather`), so the climb no longer stalls; 30 s in the
  same place with somewhere to go: a new login (`route.stuck`).
- `[route] yield_to_players` (off by default): a Mine another player stands at, or reaches first, is left to them at
  once, and Mines near a recent loss weigh less for 3 min; event `route.rival`.
- `[route] evade_hp`: a hit gives the Mine up only when it cancels the gather or leaves the HP at or under this part;
  ticks of a lasting effect are borne. 0 (default): any loss of HP is an attack, as before.
- Route telemetry: events `route.decision` (the chosen Mine, the nearer ones passed and why), `route.visit`
  (time, way flown, damage and outcome of each try) and `route.attacked` (place and monsters near);
  `scripts/route-report` turns the logs into a summary and a SQLite file.
- Route Memory (`[route] route_memory`, off by default): attacks, Gatherings and their time per 60 m
  cell, fading with age, weigh the Mine choice. `tcg route-seed` fills it from the event logs; events
  `route.memory_loaded`, `route.risk_avoided`. Offline it predicts attacks but promises no more
  Gatherings an hour (docs/design/phase-0.3.md).
- The Route goes round buildings and rocks, or over them (`[world] obstacles`, off by default).
- Auto Quest on the active Tasks only (`[quest] active_only = true`, `mode = "farm"`): the user
  accepts Tasks; Auto Quest does the objectives, nearest first, and the talks in the middle of a
  Task. The return that closes it is the user's, or with `hand_in = "auto"` its own: it flies to an
  NPC farther than 60 m when a flight item is worn, and leaves a Task with more than one reward as
  `needs_choice` until one is given (`tcg quest choose TASK N`). With nothing left it stands still, sends
  `quest.all_done` and a desktop notification, and goes on once new Tasks are active and the user
  has stopped accepting and moving for `resume_delay_s` (20). `tcg status` and `tcg quests` list the
  Tasks being worked on, ready to hand in, and blocked with the reason.
- Its hunts patrol: a loop over the spawns within `[quest] hunt_range_m` (500) of the first one,
  snapped to walkable ground, with the places where the monsters were really seen instead of the
  spawn data. Every tick, walking or not, the nearest wanted monster the Client has loaded within
  that range is fought; no fight starts below 50% HP, and it stands to rest only below
  `rest_hp_pct`, near aggressive monsters or with a single spawn.
- Jobs: the character by command, one thing at a time, with the outcome read back from memory
  (`tcg quest list | accept | deliver | do | goto | only | choose`, `tcg go X,Z | npc NAME`,
  `tcg job`, `tcg watch`, `tcg stop`; [docs/protocol/socket.md](docs/protocol/socket.md)). A job
  pauses while the user steers the character.
- `tcg char`, `tcg quest rewards ID` (each reward with what wearing it needs and what it replaces),
  `tcg equip SLOT|ITEM`, `tcg teleport list`, `tcg teleport to NAME [--dry-run]`.
- `tcg quest suggest [--minutes 60]` (the Tasks with the most exp for the time, with the assumptions),
  `tcg quest why ID`, `tcg npc list | shop | buy`, `tcg mobs`, `tcg kill`, `tcg use`, `tcg points`.
  What spends gold, items or points has `--dry-run`.
- Map obstacles (`[world] obstacles`, off by default): `tcg world-obstacles` reads the collision hulls
  of buildings and rocks ([re/notes/world-obstacles.md](re/notes/world-obstacles.md)); the flights of the
  farm mode cruise over them and land beside a roof, then walk in.
- The mount (`[mount]`, off by default; [re/notes/pet.md](re/notes/pet.md)): `ride = true` takes ground trips of
  `min_m` (80) and more on it, and a trip that would fly goes by ground instead when the real route is faster
  than the flight with its climb and landing (`nav.ride_choice`); it gets off for a fight, an NPC, a takeoff or a
  swim, and never gets on with a monster on it. `feed = true` gives one Água Fresca when the hunger state
  leaves 0 and waits for 0 again (`mount.fed`, `mount.food_out`, `mount.feed_failed`). `tcg status` shows
  `mount`. New Payload verbs `mount` and `dismount`: the Client copy needs the new `version.dll`.
- `[farm] guards`: shields cast inside a fight, before the next attack, below `guard_hp_pct` (70) or with
  `guard_attackers` (2) monsters on the character.
- A flight that cannot start where the character is (swimming, or under a roof) goes to the shore or to open
  sky first (`nav.fly_launch`); a high climb is given the time it takes.
- `Pck` reads archives split in `.pck` and `.pkx`.
- `tcg skill list` and `tcg skill learn ID|NAME` or `--all`, with `--dry-run`: skills from the class
  trainer. New Payload verb `learnskill`, so the Client copy needs the new `version.dll`.
- With wings, Auto Quest on the active Tasks flies to a hunting ground farther than 120 m too, climbs
  whenever the ground comes within 22 m, and steps aside and comes again when an NPC does not answer.
- `tcg quests` lists the service NPCs nearby (`npcs` was always empty).
- It never teleports by itself: such a Task is blocked as `needs_teleport`, with hops and fee.
- RE: the rewards to choose from on a return (award `+0x59`, `+0x5d`), the flight item slot of the
  equipment, names, prices, slots and requirements of items ([re/notes/items.md](re/notes/items.md)).
- RE: learning a skill, what it needs per level and who teaches it ([re/notes/skills.md](re/notes/skills.md)).
- RE: what each NPC sells and how the shop index counts pages ([re/notes/items.md](re/notes/items.md)).
- RE: how a finished step closes its container (template `+0x9b`, `+0x9d`, `+0x347`;
  [re/notes/quest-awards.md](re/notes/quest-awards.md)); what the move work is walking to
  ([re/notes/movement.md](re/notes/movement.md)).

### Fixed
- The Daemon froze for minutes when the only Tasks left needed a way to another island: the route search ran
  inside the tick and re-read two movemap regions for every cell. Searches now run on their own threads, with
  a time limit, while the character stands; several regions stay in memory; a site around the whole world
  is no place to go to. A tick over 5 s emits `daemon.tick_stalled`, and SIGTERM always ends the Daemon.
- Tasks of another class were offered: `list`, `suggest`, `why` and `accept` now read the classes of a Task.
- A long trip by flight or teleport first planned its walk, which could hold the Daemon for most of a
  minute; the walk is now planned only when it is walked.
- Auto Quest walked on to the NPC of a Task that had left the active list; on the active Tasks only,
  it also dragged the character back after the user teleported or steered it. The trip is now dropped
  (`quest.trip_dropped`), and in the second case it waits `resume_delay_s` of calm.
- Failed and abandoned Tasks no longer count as finished: they can be taken again and do not meet the
  premises of others.

## [0.6.0] - 2026-12-19

### Added
- RE for Auto Quest ([re/notes/quest-awards.md](re/notes/quest-awards.md)): reward choices and their
  items, the award dialog and the choice index sent; task chains (award `+0x0d` = next task) and
  sub-task order flags; collect-task gold and item checks; teleport stones ("Pedra de Teleporte",
  item class 0x27, world map travel packet 0x6d, not sent yet) and fixed-destination stones/scrolls.
- Account 3 profile (Werefox, Feiticeira).
- CLI aliases for Auto Quest: `missao-automatica-start | missao-automatica-stop` and
  `auto-quest-start | auto-quest-stop`.
- Auto Farm stat points by class: Feiticeira puts STR up to the arcane armor requirement of her
  level (capped at 54, the level 99/100 sets) and the rest in INT; Mercenary keeps Full DEX. Any
  other class, or before the class is detected from the learned skills, points are left alone.
- The class is now detected in farm mode too (it was only detected while Auto Quest ran).
- Navigator teleports: a goal at least 1.5 km away goes through the teleporters when that saves
  at least 800 m (shortest route over all teleporters, up to 5 transmits; only activated waypoints, affordable fees, the level asked).
  It walks to the teleporter, greets it, transmits, waits for the jump and walks on. A transmit
  that does not happen is sent twice (stopped 1 s before the greeting, 2.5 s before the transmit);
  then a trip still longer than 1.5 km stops (`nav.failed teleport_failed`) instead of walking. Data: `re/data/teleporters.json` and the
  Client's `world_targets.txt`; live: activated waypoints (host `+0x1480`) and money (`+0x5a0`).
  Events `nav.teleport_planned`, `nav.teleported`, `nav.teleport_failed`.

### Fixed
- Quest given and wanted items are 0x11 bytes apart, not 0x1e: every item after the first was
  read wrong (live 24755 wants 20582 and 20595).

### Changed
- Auto Leveling renamed to **Auto Farm**: `[farm]` section, `mode = "farm"`, `tcg farm-start | farm-stop`,
  `farm.*` events, `FarmEngine`. Profiles and the daemon use the new names; the old ones are refused.
- `[farm] auto_points = false` turns off the stat points spending.
- `no_tree_collision` off on both accounts: the swap also took the collision of NPCs away.
  `prepare-client` puts the original `trees.pck`/`grasses.pck` back in the copy.

## [0.5.0] - 2026-12-18

### Added
- Navigator: long trips in short legs over the movemap and terrain heights, swims included.
  - **Routes.** Avoid walls, ledges and slopes the character slides on; a swim ends on walkable ground.
  - **Stuck.** Re-plans, steps aside, jumps, goes back, recalls, then asks the advisor AI.
  - **Hazards.** Learned obstacles are shared between accounts and expire after a day.
- Auto Quest, experimental and off by default (`tcg quest-start | quest-stop | quests`).
  - Accepts, hunts and delivers kill and talk tasks, most total exp first. Chooses again after every
    delivery and level up, and levels normally while there is no task.
  - Hunts only the objectives still missing; swims to another island when this one has nothing left.
  - Leaves out bosses, elites over +2 levels, timed and party tasks, missing prerequisites.
  - Live: 20148, 20093 and 20088 delivered (25,305 exp).
- Two advisor AIs (ADR 0009): Navigator (closed action menu) and Quest Planner (task order). Their
  cost is in `tcg stats`.
- Market: shop search through the Payload (`tcg market`), `[market]` sell list.
- Route: `mines = [tid...]` limits a Route to some Mine types.
- Payload verbs: `npchello`, `taskaccept`, `taskreturn`, `transmit`, `jump`, `probe`.
- RE: tasks (templates, active and finished lists, NPC services, steps, sites, prerequisites),
  movemap and terrain formats, native jump, ground probe, water height.

### Changed
- Auto Leveling goes back to its ground through the Navigator and only picks reachable grounds.
- Spots that trapped the character are kept across restarts; the hunting circle stays clear of them.

### Known limits
- Auto Quest is paused until level 30, when flying opens (TODO.md). NPC range ignores height: under a
  raised village the server refuses the service. Tasks with steps were never finished live.

## [0.4.0] - 2026-12-18

### Added
- Auto Leveling (`[account] mode = "level"`, `[leveling]`, `tcg level-start [--here] | level-stop`).
  On one Hunting Ground:
  - **Targets.** Picks the best mob by exp/HP from elements.data, closer first; mobs attacking us come first.
  - **Skips.** Mobs another player fights, or within 25 m of another player (`leveling.ground_crowded` after 2 min), and unreachable targets (15 s with no damage and no progress → ignored for 5 min).
  - **Combat.** Select, normal attack and an automatic Rotation: every learned attack/curse skill of the class from `re/data/skills.jsonl`, dumped from `elementskill.dll`. Optional between-fight buffs.
  - **Potions.** HP potions cheapest first (`potion_hp_pct`), MP potions in a fight.
  - **Low HP.** Meditates at `rest_hp_pct` with no mob on it. Flees at `flee_hp_pct` when mobs are on it and there is no potion. Running out of potions never stops it.
  - **Loot.** Picks up potions dropped by its own kills.
  - **Points.** Full DEX at every level: STR only up to the highest dagger requirement of the level, the rest DEX (C2S 0x16).
  - **Death.** Revive in town (C2S 0x04, live), meditate, walk back, level band −1 for 30 min. It stops after 3 deaths in a row.
- Automatic Hunting Ground: on a level where the ground's mobs are 2+ levels below, it moves to
  the nearest non-aggressive ground (≥3 spawn points, within 800 m) with mobs +1 (else 0..+2)
  from the shipped spawn data (`leveling.ground_changed`).
- Payload verbs: `select`, `attack`, `cast`, `useitem`, `points`, `sit` / `stand`, `pickup`, `revive`.
  Debug commands: `tcg peek`, `tcg payload`.
- Reader: character (level, exp, attributes, target), skills, monsters, inventory items, ground items, other players.
- RE: combat natives, `send_game_data`, status points packet, sitting and dead bits (confirmed), player list (`world+0x1c`), weapon requirements, skill table through `elementskill.dll` exports (`re/tools/skilldump.cpp`).

### Changed
- The Daemon's version is now taken from the project version (it was left at 0.2.0).

## [0.3.1] - 2026-12-17

### Fixed
- Death no longer calls "revive in town" through the Payload: `0x5cab40` is a thiscall on the
  network object, not the cdecl the Payload assumed, so the first real death would have crashed
  the Client. On death the Route stops, an Incident is recorded and a notice is sent; reviving
  is mapped again in 0.4.

## [0.3.0] - 2026-12-17

### Added
- Route Area: `[route] area` polygon; the Payload asks the server for its map Mine list every
  `map_refresh_s` (no map opened) and the planner picks the best Materials per second among
  available Mines; with none available, it goes to the first to respawn and waits there.
  `route.weights` per category (0 excludes). Waypoints are only a fallback patrol.
- Route Session replaces Route Lap; events `route.session_*`, `route.target_chosen`,
  `route.mine_gone` (taken / not_there / unreachable), `route.fallback`,
  `map.respawn_observed`; `tcg stats`: per hour, sessions, respawn times per Material.
- Character watch: HP/MP (validated live), death (Incident; the revive call was withdrawn in
  0.3.1), inventory free slots (low: notice; full: Route paused + Incident).
- `[client] no_tree_collision`: `prepare-client` swaps `trees.pck`/`grasses.pck` in the copy
  (most trees lose their collision; validated in game). Client launched with `console:1`.
- `tcg map-mines`, `tcg map-request`, `tcg move-to` (debug, Route stopped).
- `re/symbols.toml`: map Mine list globals, `send_packet`, server feature bit, host HP/MP
  (confirmed); dead bit, inventory, revive in town (hypothesis until seen live).

### Fixed (live)
- A planned Mine is approached only within 25 m (objects are visible ~100 m away).
- A Mine the auto move cannot reach (no progress for 12 s) is dropped with its whole cluster
  for 30 min instead of being retried one by one.

### Known
- One cluster at x 2400..2490, z -3366..-3400 is blocked by a terrain object (map model, not
  a tree); it is dropped automatically. Route Area is still the provisional rectangle.

## [0.2.0] - 2026-12-17

### Added
- Payload: `version.dll` proxy (MinGW i686) loaded by the Client; TCP framed protocol to the
  Daemon; commands run on the UI thread through native calls (Pickup, auto move, SetItemText,
  OnCommand, IsShow) found by disassembling the Lua bindings; refuses to act unless build 2457
  and the navigator patch are verified.
- `PayloadExecutor` in the Daemon; `[client] executor = "bridge" | "payload"`;
  `tcg prepare-client` installs the Payload and leaves the Lua Bridge out in payload mode.
- `scripts/build-payload`; Ghidra helper scripts in `re/ghidra/`; `re/notes/native-calls.md`.

### Fixed (live smoke, 2026-12-17)
- Challenge image logged before its dialog is placed (`at (32,58)`): use the last placed
  position or `[challenge] image_at` (the first read had cropped the character name).
- Character crawled (~0.5 m/s) with the Client on a hidden workspace: the Daemon launches it
  with `DXVK_CONFIG` (no vsync wait, 60 fps cap).
- Payload mode presses the server list's "confirm" natively instead of the synthetic click.

### Validated live
- Logged-in session with `executor = "payload"`: native login confirm, Pickup, auto move,
  Challenge answer (SetItemText + OnCommand). The Lua Bridge stays as fallback executor.

## [0.1.0] - 2026-12-17

### Added
- C++ core (CMake, C++20, -Werror): memory reader over the Client object graph, Mine catalog,
  PCK archives, Client copy preparation (Pickup arity + navigator patches) — `tcg prepare-client`.
- `tcgd` Daemon, one per Account: session supervisor (native autologin, in-world/disconnect
  markers, relog backoff 60/120/300/600 s forever), Route/Gathering engine (detour to Mines,
  success from memory), Challenge coordinator (SetItemText/OnCommand), solver supervision,
  Unix socket API, `--observe` read-only mode.
- Observability: typed events from one schema (C++/TS/docs), daily JSON-lines logs (30 days),
  10 s snapshots, Incidents with full zstd memory dumps (100 GB cap).
- `tcg` CLI: status, stats, relog, route-start/stop, read-state, dump, pck.
- TypeScript Challenge solver on the Claude Agent SDK (`ai/packages/captcha`).
- Strict TOML Account profiles; lint gates and `scripts/check`; Catch2 and Vitest suites.
- `re/` knowledge base with `symbols.toml` generating `offsets.h`.

### Changed
- Lua Bridge reduced to a thin executor (protocol v1 files); all decisions in the Daemon.

### Removed
- Python tools (`nos.py`, `vigia.py`, `captchamina.py`, `preparar.py`), `pck.js`, Trilha UI
  (kept in tag v0.0.1).

## [0.0.1] - 2026-12-17
- Python/Lua prototype: gathering, CaptchaMina via Client functions, auto-reconnect.
