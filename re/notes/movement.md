# Movement: terrain data, client navigator, jump, ground probe

Phase 0.5 (2026-12-18). Investigation: 5 parallel agents + critic; live checks on the Heliox.

## Live-confirmed

- **Jump**: post ECMSG `{u32 0x121, 0 x 8}` (36 bytes) with `send_move_message` 0x8253d0
  (`thiscall(queue = [run + 0x68] + 8, msg)`, RET 4), as the space-bar handler 0x462200 does
  (`run = [[0x10a7bcc] + 0x1c]`). Live: y 236.54 → apex 241.53 → back in ~1.6 s; `host + 0x6e4`
  (move mode) = 3 while airborne. The handler allows 2 jumps (count at host + 0xe88) and refuses
  while sliding (mode 4), sitting or dead. **A 7-dword message crashed the client**: the queue
  copies 0x24 bytes, so the last two dwords must be zero. Payload verb `jump`.
- **Ground probe**: `VertRayTrace` 0x4674a0 — `ecx = &pos`, `edx = &hit`, one stack arg
  `&normal`, `xmm3 = length` (the client uses 1000), plain RET (caller pops), result in AL.
  Terrain plus ornament collision (buildings, rocks). Live under the host: hit.y 236.509 (host
  236.54), normal.y 1.0. Checked against the t2bk heights at five points 50–250 m away: the
  bare beach (2450, -3950) gives 215.800 = terrain to the mm; in town the ray stops on roofs and
  rocks first (254.3, 269.4 with normal.y 0.225) — it traces down from the given y. Beyond the
  loaded area it reports a hit at y 0. Payload verb `probe x y z` → state result
  `"<hit> <hit.y> <normal.y> <water>"`.
- **Water height** 0xbd03e0: 0 on land, **216.0** over the sea here. The swimming character's
  y (214.5) sits ~1.5 m below the surface.
- `host + 0xdd0` ground height (236.51 live, = probe), `+ 0x6e8` move env 0 on land.

## Static (Ghidra), not yet live

- `host + 0xa88` blocked counter: GroundMove 0x4e42a0 sets 5 when the host moved < 0.5 m in 1 s.
- Slope: contact normal.y < 0.5 → move mode 4 (slide), which blocks jumping (crystal-spike pit).
- Client navigator (`auto_move_xyz` → `CECHPWorkMove` type 5): `CECIntelligentRoute` singleton
  0x108b2a0, `Search` 0x522110 runs a hierarchical A* (`.mlu` clusters + CGAStar) **inside one
  movemap region**; on any failure (start/goal off the walkable grid, other island) or in water
  (`0x51c6f0`) the work falls back to type 0 = **straight line**. This is how the character walked
  off the "Penhasco Quebra Onda" cliff and swam. No stuck detection, no re-plan.

## Move work [decomp 0x51af00, 0x4ea280; runtime 2026-12-22]

`CECHPWorkMove` (vtable 0xdeb360, action id 1): `+0x20` destination f32[3], `+0x2c` kind: 0 straight
line (click on the ground), 1 3D line, 2 pushed direction, 3 held keys, 5 auto path (`auto_move_xyz`).
Live: kind 5 keeps the final destination for the whole walk (an NPC at (-306.9, -1983.1)); kind 3
appeared with the character jumping about (held keys, inferred) and leaves a stale or zero destination.
The Daemon compares it with its own orders to see that the user is steering
(`core/features/quest/user_watch.cpp`).

## Flight

See [flight.md](flight.md): takeoff/land ECMSG 0x170, held input ECMSG 0xdd, climb/cruise and
the live 64 m cruise flow.

## Map files (all maps: world and instances)

- `world.trn2` + `world_N.t2bk` (TBKB v6): terrain heights for **every** map; 33 x 33 f32 vertex
  heights per 64 m block (2 m grid), 4 zlib streams per block, stream 0 = heights, row 0 north.
  Fit: median error 0.01 m over 4,929 recorded positions.
- `movemap/*.prmap` (walkable, 1 bit / 1 m, row 0 **south**), `*.pdhmap` (`CBlockImage<short>`,
  walkable surface height above terrain in 1/64 m: header `{1, size, blkCols, blkRows, log2 16,
  w, h, 1.0f}`, i32 block index per 16 x 16 block (−1 = 0), u32 count, i16 blocks; rows south
  first), `.cfg` (layer list), `.mlu` (cluster graph). Only `-l0` layers exist. Movemaps cover 8
  regions of the world and 10 instances; elsewhere only terrain heights.
- Sea level in r8_9-c6_6: water surface 216.0 (live probe); swimming characters sit at y ≈ 214.5.
