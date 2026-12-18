# Phase 0.5 (cont.): Robust movement and AI quest planning

Decisions from the design session (2026-12-18). Terms: GLOSSARY.md. RE: re/notes/movement.md.

## Navigator (one component for leveling, Auto Quest, gathering)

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
