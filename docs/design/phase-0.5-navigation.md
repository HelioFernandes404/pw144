# Phase 0.5 (cont.): Robust movement and AI quest planning

Decisions from the design session (2026-12-18). Terms: GLOSSARY.md. RE: re/notes/movement.md.

## Navigator (one component for farm, Auto Quest, gathering)

1. **World-wide, data-driven**: terrain heights for every map (`*.t2bk`); where a movemap exists
   (`.prmap` walkable + `.pdhmap` platform heights) it is the walkable truth; elsewhere walkability
   is derived from terrain slope/steps plus live probes (`VertRayTrace`) and learned hazards.
2. **Reachability gate**: unknown position = unreachable; the start snaps to the largest island
   within 30–50 m; grounds, NPCs and Mines must be on the character's island (or a planned
   crossing); hunting grounds need ≥ 70 % walkable cells; a target stuck N times is blacklisted.
3. **Never one long moveto**: the Daemon plans A* (step limit, slope and drop-edge costs, hazards)
   and sends 15–25 m legs between walkable cells of one island, so the client never falls back
   to its straight line.
4. **Watchdog** every tick: no progress, client gave up, slide (mode 4), fall (Δy > 5 m), swim
   (y at the water level on a non-walkable cell) → re-plan, not blind escapes.
5. **Recovery ladder**: re-plan with the stuck edge blocked → side-step to a walkable cell → back
   to the last good waypoint → other goal → jump (native, ≤ 5 m) → recall 167 (cooldown tracked,
   hold while casting) → **Navigator AI** → stop and notify.
6. **Swimming** is allowed whenever needed, but a swim always aims at an exit cell: walkable and
   ≤ 2 m above the water. Teleport (world map) is tried first for other islands.
7. **Hazards** (pits, walls, drop edges, crossings) are stored per map in
   `runs/shared/hazards-<map>.json`, shared by every Account.

## Auto Quest AI (Quest Planner)

| # | Decision |
|---|---|
| 1 | Rank by exp per minute (walk + kills + delivery) |
| 2 | Elite monsters only up to +2 levels; bosses never |
| 3 | Tasks without exp only for a useful item reward |
| 4 | Kill, talk and monster-drop tasks now; ground collection later; no escort, party, timed, PvP or bought-item tasks |
| 5 | Looks up to 3 tasks ahead in a chain |
| 6 | Other islands only when the current one has no good task |
| 7 | Reward choice: best item for the character, else the most valuable |
| 8 | Refusal history is given to the AI to infer prerequisites; backoff stays |
| 9 | Called only when the task list changes; no rate limit; Opus 5.5; cost logged |
| 10 | AI down → nearest reachable task with the new filters |

## Status (2026-12-18)

Done and live-tested on the Heliox:

- RE: native jump, ground probe, water height (re/notes/movement.md); task template table,
  reward exp/gold (three award types), time limit, party size; boss/elite by HP ratio
  (re/notes/quests.md).
- Terrain heights (`game::Terrain`) and a terrain A* with swims that end on beaches; the movemap's
  walls win on land. Movemap routes avoid hazards.
- `features::Navigator`: legs, detour vs. stuck, ladder (re-plan + hazard, step aside, jump,
  back, recall with cooldown), advisor hook; shared hazards in `runs/shared/hazards-world.json`.
  Auto Quest trips and the farm way back use it. Live: 230 m across town in ~60 s; a ground on
  another island is swapped for a reachable one, then reached with no stuck event.
- Quest filters (timed, party, boss, elite > +2, no exp) and facts from the Client; the Quest
  Planner ranks the candidates (live: picks a talk task in the started chain, leaves out a
  level-52 target; ~US$0.02 per call). Navigator advisor answers from the closed menu (live).
- `tcg stats`: `ai_calls` (calls, tokens, cost per agent) and `navigation` counts.

Flight (2026-12-19): far trips without a worthwhile teleport route take off (ECMSG 0x170),
climb 64 m with held up input (ECMSG 0xdd every frame, payload `hold` thread), cruise with the
native auto-move at that altitude, then stop and land. Teleports keep priority when they save
at least 800 m; the Navigator advisor can also choose `fly`. Details: `re/notes/flight.md`.

Still open:

- Hazards are one world file (`hazards-world.json`), not one per map; they expire after 24 h.
- Ladder, growing hazards, trails and solids in walking plans since 2026-12-23: `re/notes/walking.md`.

- Teleport-first crossing (world map / transmit service): not reverse-engineered yet; crossings
  swim for now.
- Reward choice (#7): the award item list is not decoded; the Daemon still returns choice 0.
- Chains (#5): the next-task link in tasks.data is not decoded; the planner only sees active
  tasks and the refusal history.
- Water level is one constant (216, this sea); other seas and lakes need the live probe.

## Routes and tasks, 2026-12-18

- Tasks are ranked by total exp, not exp per minute. Returns without exp on another island wait for
  the hunts. A rare monster is waited for in proportion to the task's exp (10 to 45 min).
- Terrain routes come before the movemap's: the movemap marks slopes above about 60 degrees
  walkable, and the Client slides there. Such cells cost 15 times more; they are not forbidden,
  because a bridge over steep ground looks the same to the height grid.
- Islands under 5,000 m2 are ledges, not landings. Swims keep off the shore.
- Movemap rows are stored south first.
