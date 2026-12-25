# Walking: what stops the character, and what is remembered

Code: `core/features/navigator.*` (ladder), `walk_memory.*` (hazards, trails), `core/game/terrain.*`
(search), `core/apps/daemon/hazard_store.*` (shared files).

## Why it stood still (2026-12-23)

- The movemap marks the ground between the ribs of the carcass at world (-1500, 841) as walkable
  (runtime: the character stood there for 3 minutes). The litmodel hulls in
  `runs/shared/obstacles-world.bin` do have it (game data: tops 9 m over the ground, x -1512..-1480,
  z 834..852). Until then only flights read that map.
- A learned hazard was a 5 m circle centred 4 m ahead, so the character stood inside it, and both searches
  refused every cell inside a circle: from there no plan existed and it walked straight into the same
  place (code reading).
- The square of Cidade das Feras has the same kind of trap between pillars at (-1486, 981), also in the
  obstacle map.

## What plans do now

- `TerrainRouteOptions::solid`: a cell with a hull more than 1.5 m over the terrain costs 6 times, the cells
  beside it 2 times. It is a cost, not a wall: the map holds only tops, and a gate or a roof looks the same.
  Needs `[world] obstacles = true`.
- A leg ends where the straight line to the next one would cut through a solid or a hazard.
- A step that leads out of a hazard is allowed (`Hazard::stops`). A hazard never covers the goal.
- The movemap-only search (used when the terrain search finds nothing) does not know the solids.

## Ladder on foot

No progress for 4 s: mark the place, back off 8 m along the way it came, side 8 m (both), jump forward,
side 16 m and 24 m (both), 2.5 s each. Then Portal da Cidade when teleports are allowed, else
`nav.failed` reason `blocked`. Stuck within 30 m of the same place for 34 s: the same end. A trip asked for
with `tcg go` never waits for the advisor; its job ends `failed`, reason `blocked`, `result.map` = where.

## The last metres to an NPC (2026-12-24)

Runtime, both WBs, four visits to the NPC at map 444,564: they touch something 5.2 m from it after about 10 s. The ladder
above walked off and back for a minute, `around` for another, and then the NPC answered from 5.2 m, 4 times out of 4. From
6.4 m it is refused ("Serviço não disponível"). So `quest-run` ends the trip once it is within `TALK_M` (5.5 m) and gets no nearer
for 2 s, asks from there, and goes round only after a refusal.

## Shared files (`runs/shared`)

- `hazards-world.json` `[x, z, r, unix time]`: hits that touch merge into one circle, up to 22 m. Expires
  after 24 h. Walking through one shrinks it.
- `trails-world.json`: ways of 30 m and more walked without a stuck, a point every 8 m, at most 300.
  Followed (either way) after a stuck, or at once when a hazard lies on the straight way.
- Each Daemon re-reads both within 5 s of a change by another.

## To and fro before a wall (346,241, 2026-12-24)

Runtime: both WBs, mounted, spent a minute at world (-541,-3090) with no `nav.stuck`. The track shows one going 3 m up and
down a slope every 5 s, the other 45 m back and forth every 17 s. Asm not needed, it was ours: more than `movingM` moved without closing in counts
as "walking round something", which only re-plans, and the new plan's first leg lies under the feet, so reaching
it set the counter of re-plans back to 0. Now a second such stop within `sameTurnM` (8 m) of an earlier one on the trip is a stuck: hazard, back off, new plan.
