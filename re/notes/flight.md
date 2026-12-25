# Flight: takeoff, climb, cruise, land

Phase 0.6 (2026-12-19). Static RE (Ghidra) and live checks on account 2 (level 72), Client
build 2457.

## Live-confirmed

- **Takeoff**: ECMSG `{u32 0x170, 0, 0, 0, 0x60, 0...}` (9 dwords) through
  `send_move_message` 0x8253d0; handler `0x4e88e5` at `0x4e8971` sets bit `0x10` of
  `host + 0x764` and starts `CECHPWorkFly` (work type 8). Live: `state 0x2000 -> 0x2010`,
  `move_env +0x6e8 0 -> 2`, `move_mode +0x6e4 1`, `y +2.0 m` during the takeoff animation
  (~1.4 s). Payload verb `fly`.
- **Land**: ECMSG `{u32 0x170, 0, 0, 0, 0x61, ...}`; same handler clears bit `0x10`, sets
  `move_env = 0` and starts `CECHPWorkFall` (work type 9) when the character is airborne.
  Land from 64 m descends at ~5 m/s; wait until `y <= host+0xdd0 (ground height) + 2`, not
  `env == 0` (env clears immediately on the land message). Payload verb `land`.
- **Movement input**: ECMSG `{u32 0xdd, 0, 0, sub, ...}`; handler `0x4e5b44` ORs a bitmask
  into `host + 0xaf8`: sub 0..7 = 8-way (`0x1/0x2/0x4/0x8` pairs), **8 = up (`0x10`)**,
  **9 = down (`0x20`)**. The host tick `0x501f60` resets `host + 0xaf8` to 0 every frame, so
  a held input has to be posted every frame (the Client's own poller `0x461630` does this
  from key bindings). Live: posts at 4-8 ms intervals climb; a 15 ms `WM_TIMER` was
  unreliable (pauses). Payload verbs `input <sub>` (one shot) and `hold <0..9|-1>` (thread
  posting every 2 ms, at most one message pending per UI pump, through the window message loop).
- **Climb**: while flying, `CECHPWorkMove` helper `0x51c6f0` (mode 3) adds the up unit vector
  `0xf3e454 = (0,1,0)`, accelerates at 3 m/s² toward `host+0x534 = 7.5 m/s`. Live: from
  ground 245.3, 6 s of up input reached y 260.9; after ~10 s reached 333 (there is no 64 m
  client cap; 64 m is our cruise target above the takeoff ground).
- **Cruise**: `auto_move_xyz` (0x81aa10) sends ECMSG `0x14a` subtype 3; handler `0x4ea280`
  creates `CECHPWorkMove` mode 5. While flying it ignores the destination Y and cruises at
  the **current altitude** toward X/Z. Live: at y 330, `moveto 950 -1850` flew 141 m at
  ~5.15 m/s with y constant 330.25 and stopped at the destination. `stop` before `land`
  avoids the path work fighting the fall work.
- **Ground probe / landing**: `host + 0xdd0` keeps the takeoff height while flying (corrected 2026-12-22, world-obstacles.md); `probe`
  from y 300 at (779,-2029) returned ground 221.62 (no ceiling there, the stall was the
  timer issue above). `VertRayTrace` 0x4674a0 unchanged.
- **Up input during the auto-move is ignored** [runtime, 2026-12-22 UTC, account 2]: `hold 8` for
  2.5 s in a cruise at 7.4 m/s left y at 285.6 and the speed unchanged. No diagonal climb that way.
- **3D destination: diagonal climb** [decomp + runtime, 2026-12-22 UTC, account 2]: `CECHPWorkMove`
  (`SetDestination` 0x51af00) has destination type 1, a straight 3D line that uses the height; the
  go-to handler 0x4ea280 only ever asks for types 0 and 5 (both keep the height). Payload verb
  `flyto <x> <z> <y>` finds or creates the move work as that handler does and sets type 1. Live: on
  a 1:2 ramp it climbs 3.4 m/s while moving 6.8 m/s (7.5 m/s in all), and `moveto` takes over without a stop.
- **The gather order from the air is a straight 3D line** [runtime, same trip]: from 20 m away and
  48 m up it flew down at 7.0 m/s vertical + 2.7 m/s horizontal (~7.5 m/s in total).

## The takeoff is server-authorized (runtime + decomp, 2026-12-21)

- [decomp] `0x8bd8d0` is the S2C game-data dispatcher: server command **0x3c** (takeoff)
  posts ECMSG `0x170` sub `0x60`, **0x3d** (landing) posts `0x170` sub `0x61`. So the Client
  flies only after the server says so; our Payload `fly`/`land` post the ECMSG locally and the
  server never hears about it.
- [runtime, 20 Hz position samples, account 2] after `fly` + `hold 8` the character climbs
  smoothly 220.5 -> 236.0 m, then the server snaps it back to 231.9; again to 235.7 -> 233.3; then
  every ~0.5 m of climb is snapped back to 233.28 (the server's last accepted height). This is the
  "flicker" the user saw while climbing and cruising, and the cause of every `climb_stalled`.
- [decomp] The real request: `host_cmd_fly` `0x4e3340` (thiscall, ecx = host, one unused stack
  dword, RET 4). Needs `host_can_do(4)` and an item in equip slot 12 (`[host+0xf9c]`, flag
  `+0x38` bit 13 clear); not when move_env is 2, nor in water unless `0x50c880`. It sends the
  generic use-item C2S `0x28 {u8 pack 1, u8 count 1, u16 slot 12, u32 tid}` through `0x836b50`
  (batched); while work 10 runs it sends C2S `0x2f` instead. The same call toggles landing.
- [runtime, 2026-12-21, account 2] Payload `fly` now calls it: takeoff, climb 235 -> 294.7 m
  (60 m), straight cruise ~9.4 m/s, **0 rollbacks** in 1744 samples over 60 s. Calling it without
  the stack dword crashed the Client (stack imbalance).

## Static

- `0x4e88e5` (ECMSG 0x170): sub 0x60 creates work 8 `CECHPWorkFly`; sub 0x61 clears flying
  and creates work 9 `CECHPWorkFall` (`+0x3c = 1`), or calls `0x5377b0(0)` when dead/water.
- `0x461630` (keyboard input poll): reads key bindings for actions 0x1c/0x1d/0x56/0x59 (fly
  up/down while env 1/2) and posts 0xdd with `sub = 8/9` every frame; also posts 0xdf
  (camera turn).
- `0x501f60` host tick: calls `0x504dc0` ground/water physics, ticks the work manager, then
  zeroes `host+0xaf8` and `host+0xe90`.
- `CECHPWorkMove` vtable `0xdeb360`; mode 3 manual input at `0x51d31f`, mode 5 auto path at
  `0x51c6f0`/`0x4ea280`; `0x51c6f0` mode 3 reads `host+0x534` speed and refuses motion when
  `host+0xa88 >= 3`.
- `auto_move_xyz` 0x81aa10 builds `{u32 0x14a, 0, 0, 3, x, y, z, MsgDataAutoMove*}`; the
  handler ignores Y in mode 5.

## Navigator integration

`NavConfig::allowFly` (enabled by the Daemon) lets a trip whose straight distance is at
least `flyMinWalkM` (1200 m) take off when no worthwhile teleport route was chosen, climb
`flyAltitudeM` (64 m) above the takeoff ground, release up input, `moveTo` the goal at that
altitude, then `stop` + `land` and wait for the ground. Teleports keep priority when the
route saves at least `teleportMinSaveM` (800 m). The Navigator advisor has the `fly` action
for a stuck trip. Events: `nav.fly_started`, `nav.fly_landed`, `nav.fly_failed`.

## No takeoff while swimming (2026-12-22)

With `move_env` 1 the takeoff is refused, at the surface too — runtime, account 4 (seen by
`scripts/quest-run`, which swims ashore first). The Navigator goes to dry, even ground 1.5 to 12 m over the
swimmer (`launchSpot`, core/features/flight_shape.cpp), and only without any in reach swims up and tries.

## Landing on an island in the sky [runtime, 2026-12-24]

- `motion.ground` is the terrain's height: standing on the island of NPC 2259 (map 468,568, floor 472) it says 228. The Daemon
  waited for it, failed with `land_timeout` after 45 s, and both characters ended in the water below (208). A height that
  stays the same for 3 s, not airborne, is now a landing (`FlightConfig::landStillMs`).
- "Espírito Celeste" (63668) is worn in slot 12 and lasts 15 days: unix expiry at item +0x10 [live: exactly 15.0 days after use].
