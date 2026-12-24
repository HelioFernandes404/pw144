# World obstacles: buildings, rocks, trees (static files)

Investigated 2026-12-22. Code: `core/game/obstacles.*`, test `core/tests/test_obstacles.cpp`.

## Collision hulls (runtime-checked)

- `litmodels.pck` + `litmodels.pkx` are one byte stream cut at 2 GB (trailer and table at the end of the
  `.pkx`). `litmodels\world\<sub-terrain>\litmodel_<id>.bmd`: 23,361 models, 16,853 with collision.
- `.bmd` ("MOXB"): `0x10000002`, or `0x80000001` + one byte + `0x10000002`; then scale vec3, dir vec3,
  up vec3, **position vec3 (world)**, mesh count. Meshes hold local vertices and are not needed.
- After the meshes, convex hulls in **world coordinates**: `center vec3, half size vec3, min vec3,
  max vec3, u32 0, u32 planes`, then per plane `normal vec3, f32 dist, u8` (17 bytes); a point is inside
  when `normal . p <= dist` for all. 374,194 hulls. The code finds them by the box agreeing with itself,
  not by walking the meshes (source: static).
- Check against live `probe` rays: 287.7 / 287.8 at (-746.7, -1257.9), 271.8 / 271.8 at (-746, -1200),
  307.1 / 307.1 at (-690, -1290).
- Check against account 2's snapshots taken on foot: 198 of 199 standing more than 2 m over the terrain
  match an obstacle top within 1.5 m; 0 false tops in 2,300 standing on the terrain.
- Two probes hit the ground under a hull: (-746, -1305) under one at 320-360 m, (-746, -1322) under one
  at 223-254 m. Hypothesis: those rays began below it (their start height was not recorded).
- The grid is conservative (runtime, account 4): a cell keeps its highest point, so roof edges read a few
  metres high, and at (-746, -1322) it says 234 where a probe from above saw open ground at 219.5. NPC 3285
  stands at 222 inside a building with its roof near 300: land beside it and walk in.
- Five hulls are boxes of a whole 1024 m sub-terrain, y -42..1458: left out (a probe inside one saw the
  bare beach).

## Every floor, and walls ahead (2026-12-23)

- `tcg world-obstacles` also writes `runs/shared/solids-world.bin`: the hulls themselves by 64 m block
  (`HullMap`). `tcg probe X,Y,Z [X,Y,Z ...]` (offline, world coordinates, no terrain) gives each point's
  solid parts, lowest first, and `hit_m`: metres from the first point to the first solid on the straight line.
- Against live `probe` rays started 1 m over each floor, around (721, -2884): 29 of 33 equal within 0.15 m
  (runtime). One other hit the terrain, which is not in the file; in three the game answered with a height
  over the start of the ray (0.0 to 6.3 m), cause unknown.
- The rock that stopped account 4 at 472,262 on its way to NPC 29181 is seen 10.6 m ahead (runtime).
- `hit_m` 0 means that the line starts inside a solid: start it at chest height, not at the feet.

## Placement and trees (static, hypothesis)

- `world.ecbsd` ("MOXBFDSB", 12, 88): 88 names `BSData\N.dat`, then 22,981 `.bmd` names, each after its
  position, dir and up (the same as in the model).
- `bsdata\N.dat`: zlib pieces of 32,768 bytes, sparse bits; meaning unknown.
- `world.ecwld` ("DWCE", 12): 8192 x 11264 m in 64 m blocks, 128 x 176 block offsets from 0x74; tree type
  names at 0x2a36a6 (`.spt`, `.dds`). A record `u32 type, vec3 position` finds only 1,946 trees standing
  on the terrain, so the tree list is **not** solved, and tree heights (`.spt`) were not read.

## Ground probe while flying

`host + 0xdd0` does not follow the character in flight: 1,599 of 1,599 pairs of snapshots over 20 m apart in
the air read the same value (runtime). It is the height last stood on; only samples on foot are usable.
This corrects "updates while flying" in flight.md.
