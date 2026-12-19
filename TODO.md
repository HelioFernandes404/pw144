# TODO: phase 0.5 (Auto Quest, Navigator, advisor AIs)

Agreed but not done yet. Design: [docs/design/phase-0.5-navigation.md](docs/design/phase-0.5-navigation.md),
[ADR 0009](docs/adr/0009-two-advisor-ais.md). Updated 2026-12-18.

## Paused: Auto Quest until level 30 (user decision, 2026-12-18)

On foot it loses too much to cliffs, water and multi-floor villages; flying opens at level 30. It
stays off (`tcg quest-start` is manual) and Auto Farm goes on. To pick up then:

- [ ] Flying in the Navigator (straight trips over water and cliffs).
- [ ] **Floors:** the NPC range is 2D only. At the village of 24976/24977/24978 (floor y 249, terrain
      216) the character fell under the floor and the server refused the accepts of 20128. Compare
      heights before the hello. The refusal of 20441 (NPC at y 258) is unexplained.
- [ ] Container tasks (20128, 20138) and sites: built and unit tested, never finished live.

## 1. Auto Quest loop

- [x] **Talk task delivery (method 3).** The hello was sent while still walking; the engine now
      stands still for 1 s first, and talks once more after silence (accepts too). Live: 4 delivered,
      1 accepted, 0 refused.
- [x] **Most total exp first**, chosen again after every delivery and level up; hunting is only the
      fallback. Other islands when this one has nothing left. Live: swam across, killed the target of
      Notícia Ruim (20148) and delivered it: 15,000 exp, level 18.
- [ ] **Keep the loop fed:** after the kill tasks of this island, what pays is collect tasks
      (method 2, e.g. 20147: 15,300 exp), container tasks (method 0) and other continents (teleport).
      Profession tasks (150 exp) are out: not worth the time.
- [ ] **Unattended run for hours.**

## Next phase (decided 2026-12-19)

- Auto Farm will be discontinued; teleport navigation is the priority. Removing the farm code is
  not decided yet (ask first).
- Teleport stone: same waypoint mapping, usable anywhere when not in combat (user). Item and use
  path not mapped yet.

## 2. Agreed features not built

- [x] **Teleport first, then swim**: the Navigator uses teleporters for far goals (phase 0.6).
- [ ] **Reward choice:** best item for the class and level, else the most valuable. Always choice 0
      today. Needs the award item list (count at award `+0x59`, entries at `+0x5d`).
- [ ] **Task chains:** look up to 3 tasks ahead. The link is known (award `+0x0d`,
      `re/notes/quests.md`); it is not in `symbols.toml` or given to the planner yet.
- [ ] **Collect tasks (method 2)** for monster drops. Needs the drop table.
- [ ] **Tasks without exp but with a useful item.** Filtered out today (`no_exp`) before the planner
      sees them; depends on the reward item list.

## 3. Works anywhere, any account

- [ ] **Water level per map.** Fixed at 216 (`kWaterLevel`); read it from the Client (`0xbd03e0`).
- [ ] **Hazards per map** (`hazards-<map>.json`). All go to `hazards-world.json` today.
- [ ] **Walkable grounds:** require at least 70% walkable area; drop a ground after N stuck trips.
- [ ] **Farm traps into the shared hazards.** `traps.json` is still separate.
- [ ] **Real recall cooldown** from the skill list, instead of assuming 30 minutes.
- [ ] **Test on account 2.** Everything was tested on the Heliox only.

## 4. Built, not confirmed live

- [ ] Navigator advisor and hazard saving with farm only (quest mode stopped).
- [ ] Planner: empty plan accepts nothing, pending plan waits, monster level cap. The last run had
      no candidates, so none of this ran.
- [ ] Class from the learned skills; check the class id names against the Client.
- [ ] `tcg stats` input tokens including the prompt cache.
- [x] Swimming across water and leaving at a beach.
