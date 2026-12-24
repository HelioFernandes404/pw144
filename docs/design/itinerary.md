# Itinerary: one choice between stone, horse, wings and feet

Status: step 1 and the first half of step 2 built (2026-12-23): `core/features/itinerary.*`, `tcg itinerary`, `itinerary()` in `scripts/quest-run`. Over 65 recorded trips it plans 70 min where 98 were spent (estimate). `quest-plan`, the memory of places and the call to the agent are not built. Asked for by the user: going to a quest and handing it in should
pick the best way by itself, because the horse is often faster than flying, and some NPCs stand in the sky.

## Why

Account 4, 2026-12-23, 2.6 h of position track: **63% of the time was travel**, 26% hunting, 7% at NPCs.

| Way | Measured | Fixed cost |
|---|---|---|
| Horse (Cavalo Inicial) | 8.0-8.6 m/s | 3.3 s to get on, 1.5 s to get off |
| Wings | 5.5 m/s, level and climbing | takeoff, climb and landing |
| Feet | 4.8 m/s | none |
| Swimming | 3.0 m/s | cannot mount or use the stone in a fight |
| Teleport stone | any distance | about 6 s, one stone, lands at a waypoint |

So the horse wins while its path is under about 1.45 times the straight line, more when the flight has to climb.
Of the 121 Daemon trips with a choice, the horse got stuck at least once in 27 of 93 and the wings in 4 of 28:
the horse is faster but less certain, and that risk is not in the estimate today.

The choice is split in three places that do not share numbers: `stone()` in `scripts/quest-run` (a flat
5 m/s), `Navigator` `ride_choice` in the Daemon (horse against wings), and `scripts/quest-plan`.

## Use cases

| # | Situation | Way |
|---|---|---|
| 1 | Under 80 m, nothing between | feet |
| 2 | Open ground | horse |
| 3 | River, wall or mountain between | horse round it or wings over it, by seconds |
| 4 | Far | stone to the waypoint that leaves the shortest rest, then 1-3 again |
| 5 | NPC on a deck in the sky, or on a plateau | wings, landing at its height |
| 6 | NPC in a building or behind a wall | any way to the side that sees it (`tcg probe`), last metres on foot |
| 7 | Leaving from under a roof | walk to open sky near by; a stone if none |
| 8 | In the water | take off from the surface; without wings, the nearest shore |
| 9 | Attacked | kill first: no horse and no stone in a fight |
| 10 | Aggressive monsters on the way | wings above them |
| 11 | Prey that flies | arrive flying, no landing |
| 12 | Something to do under water | wings or horse to the shore, then dive |
| 13 | No wings (WB under level 30), or few stones left | the same choice without that way |
| 14 | A step that covers an area | stop as soon as the step closes |
| 15 | Boxed in | stone, then Portal da Cidade (167) |

## Design

1. **Itinerary**: a list of legs (way, from, to, seconds). Every combination of at most stone + one or two legs is
   priced and the cheapest is taken. A pure function: runner, plan and Daemon use the same numbers.
2. **Price** = fixed cost + metres / speed + climb + (chance of getting stuck there x its cost).
3. **What the goal is**, from the solids of the map: on the ground, on a deck, under a roof, in water.
4. **Memory of places**: each leg writes its estimate and what it took. A way that failed at a goal costs more
   there next time; one that worked is preferred.
5. **Changing its mind**: no progress for 20 s means a new itinerary from where the character is, without the way
   that failed. After two failures it calls the agent.
6. **The agent (Claude)**: not in each step, which has to be decided in milliseconds. It gets the case after two
   failures (place, ways tried, picture), takes the character out, and writes the way in the memory of places. It
   also reviews the slowest legs of the day.

## Steps

1. One price function with the measured numbers; replay it over the recorded trips. Target: total estimated
   travel below what was really spent, before it moves a character.
2. `quest-run` uses it for going to a quest and handing it in; then `quest-plan`.
3. Memory of places and the change of mind.
4. The call to the agent.
