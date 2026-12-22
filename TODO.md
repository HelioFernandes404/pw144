# TODO: gather (Route)

The only focus since 2026-12-21 (user decision).
Engine: `core/features/gathering.cpp`, `route_planner.cpp`, `flight.cpp`; loop: `gather_activity.cpp`.
Design: [docs/design/phase-0.3.md](docs/design/phase-0.3.md).

**Baseline** (account 2, flying Route Sessions of 2026-12-21, 100 min, several versions and test
runs mixed): 56 gathered, **33/h**. Time: flying to Mines 59%, successful gathers 19%, failed
gathers 11%, evading 8%. A ~100 m trip takes 21-27 s; a gather 17 s (medians).

## 1. Shorter trips (59% of the time)

- [x] **Low cruise from the map's heights.** Was 60 m over the last Mine on every leg (8 s up, 7 s
      down); now `fly_clearance_m` (25) over the highest ground of the leg. Works live (2026-12-22).
- [x] **Diagonal way down.** The gather order flies a straight 3D line, so it is given as soon as that
      line is clear of the ground, even before the climb ends. Works live (2026-12-22).
- [x] **No takeoff wait when already airborne** (was 1.8 s on every leg). Not confirmed live yet.
- [x] **Diagonal climb.** Payload verb `flyto` (3D destination, `re/notes/flight.md`): a 1:2 or 1:1
      ramp when the ground allows it, else straight up. Works live (2026-12-22).
      After a hit or for a near Mine, a 2:1 ramp (16 of 39 climbs went straight). Not confirmed live yet.
- [ ] **AI advisor for a blocked flight:** only if the logs show flights blocked by things the terrain
      does not have (trees, buildings) that the 30 m climbs do not clear.

## 2. Better choice of Mine

- [x] **Distance along the real course.** Was the straight line: a Mine "229 m" away got a 7-leg,
      ~1,700 m course (2026-12-22). Now scored by the `airPath` course. Not confirmed live yet.
- [ ] **Shorter ways round a zone.** The drawn trails are one big loop; go round the zone's own
      corners, or over it, when that is shorter.
- [x] **Planner with flight costs.** 8 s + 7 m/s + 2 s per extra leg, 17 s per gather (measured),
      instead of walking at 4.5 m/s and 8 s. Not confirmed live yet.
- [ ] **Look ahead.** It takes the best single next Mine; score short chains, so clusters win.
- [ ] **Drop an absent Mine from the air.** `not_there` (28 times) costs the whole trip plus ~8 s on
      the spot, and objects are visible from ~100 m. Decide on the way, once in view range.
- [ ] **Be there at the respawn.** Respawn is steady at 615-616 s: count Mines about to respawn as
      candidates, with the wait as a cost.

## 3. Fewer lost gathers

- [x] **Rise also for a near Mine.** After a hit with the next Mine nearer than `fly_min_m`, no flight
      started and it waited on the ground, hit for 2 min (2026-12-22 02:14 UTC). Not confirmed live yet.
      First version began and ended a flight every tick right after a restart; fixed with the real ground.
- [x] **Learn from a death.** Both deaths of 2026-12-22 were at the same spot, and it went back there after
      the revive. A death now closes the Mines within 100 m until the Daemon restarts; `dangers` in
      the profile closes known spots for good. Not confirmed live yet.
- [ ] **Guarded Mines.** `attacked` 9 times, 25 evades. Remember the spots that attack across
      sessions and lower their score, instead of only a 10 min hold.
- [x] **Hit on the way is not a guarded Mine.** With the gather order given from 80 m, a hit in the air
      far from the Mine dropped it for 10 min (3 in a row). Not confirmed live yet.
- [x] **Safe after a hit in low flight.** It died at 25 m up (2026-12-22 01:15 UTC): hits of ~1,450 while
      it went from Mine to Mine inside the monsters' reach. Now a hit sends it up to `fly_altitude_m`,
      with no way down for 10 s, nor under 50% HP until it is back to 80%. Not confirmed live yet.
- [ ] **Confirm the progress-based gather.** `gather_timeout` (8) all came before it, none after;
      watch a long run.
- [ ] **Ratcheting altitude.** Legs reached 656 m; the cruise is now set over the last Mine's height.
      Confirm in a long run, with hills.

## 4. Unattended for 24 h

- [ ] **Full bag.** It only pauses the Route and records an Incident. Decide with the user: sell
      (booth, NPC), store or stop somewhere safe.
- [ ] **Safe pause.** Paused (full bag) the character stays where it is; keep it in the air.
- [ ] **24 h run on account 2** without help.

## 5. Measure

- [ ] **Real rate in `tcg stats`.** `per_hour` divides by the window (2.8/h today), not by the time
      in Route Sessions.
- [ ] **Time split in `tcg stats`:** flying, gathering, failed, evading, waiting; per version.
- [ ] **Value per hour:** gathered materials x market price, to choose `mines` and `weights`.
