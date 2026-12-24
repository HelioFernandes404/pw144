# What the Route does at a Mine

One order of priority, decided in one pure function: `decideAtMine` (`core/features/at_mine.h`).

0. Another player attacks (HP lost, they have us as target, no monster does), or one who did in the last 15 min comes in view:
   leave sideways at once, and choose no Mine within 300 m of where they were last seen. The same one again after 45 s out of sight, or a death by them: wait
   10 min in a safe zone (`region.clt`). Never fight back (`Hostiles`, `flee_players`).
1. Hit with HP at `evade_hp` or less, or under 1.5 times that hit: leave.
2. Our gather runs: go on, whatever is around.
3. Another player has the Mine, or gets there first: go to the next.
4. A hit cancelled the gather, or a monster known to cancel gathers targets us: give the Mine up for 10 min. No second try after a
   wait: it won 7 of 11, under the 80% it had to (user, 2026-12-23).
5. Otherwise gather. Unknown monsters are tried: the mob book learns from it.

Leaving while the gather still runs: the server is told to end it (C2S 0x2a) and the flight starts when the Client lets go, 1.5 s at most;
before, the Client held the character and the climb stalled. In the same place for 30 s with somewhere to go: a new login (`route.stuck`).

Before going, the choice of the Mine counts the seconds its monsters are expected to cost (`MobBook::guardedSeconds`: a kind that
cancels lives within 16 m, by how the visits there ended). It is never forbidden, only dearer.

A new rule goes into that function, not into the engine, and needs numbers from `scripts/route-report` first.

Tests: `test_at_mine.cpp` goes through every situation; `test_route_combinations.cpp` flies the engine through random
worlds and checks what must always hold. A longer hunt: `TCG_ROUTE_WORLDS=1000 TCG_ROUTE_SEED=5000 tcg_tests "the Route's*"`;
`TCG_ROUTE_TRACE=1` shows more ticks of a failure.

## Accelerated flight

`RushFlight` (`rush_min_m`, 0 = off): on with that many metres or more to the Mine and 5 s of charge or more, off 25 m before it and
when hovering, gathering, evading, paused or stopped, always as confirmed in memory. The server allows it on again 20 s after the last
time. The flyer burns charge standing still too. Facts: `re/notes/flight-accel.md`; use: `route.rush`.
