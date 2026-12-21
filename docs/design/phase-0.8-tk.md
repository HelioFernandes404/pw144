# Phase 0.8: deterministic TK

Decisions from the design session of 2026-12-21 (GLOSSARY: TK, Tier). Game data and the
task tree are in [re/notes/tk.md](../../re/notes/tk.md).

## Goal

TK runs as its own activity, in code only and deterministically, on account 2 (level 70,
Tier 70–74). AI is added later, only where the code proves hard, starting from the
Incidents this phase records.

## Decisions

1. **Determinism.** An explicit state machine. Each step is confirmed by reading memory
   (item in the pack, Task active, kill counter) before moving on. Each step has a timeout and a
   defined recovery. No LLM in the flow (no quest planner, no navigator advisor). The same state
   read from memory always gives the same action.
2. **Scope.** Only Tier 70–74 is enabled. The other Tiers sit in a data table (root Task, token,
   shop index, price, NPC, level band) and stay disabled until validated live.
3. **Loop, decided from memory each tick:**
   - TK root Task active → do the next missing part;
   - else a token in the pack → accept at the envoy;
   - else → buy the token at the envoy;
   - TK delivered → start again.

   The loop needs no stored progress, so it resumes after a relog or daemon restart.
4. **Sub-task choice (5 "Por Justiça" containers).** Decided after the first live check (are all
   five active, or one?). Until then the code works on the active container with the most
   progress, ties broken by list order, and never mixes containers.
5. **Order:** buy → accept (the wait clock starts) → box to the Líder da Vila Perdida (9426) →
   70 kills → back to the envoy (14335), wait there if the timer has not run out → turn in.
   The real timer (1200 s in the data, "60 minutos" in the text) is checked live.
6. **Navigation:** the existing Navigator (walk, flight, teleports), with the advisor off while TK
   runs and no 900 m reach limit. TK flies when the trip is longer than `fly_min_m` (default 300).
   Destinations come from data: the nearest envoy spawn, the single 9426 spawn, the active kill
   Task's monster spawns.
7. **Own activity:** `[account] mode = "tk"` starts it after login and every relog;
   `tcg tk-start` / `tk-stop` control it by hand; settings live in `[tk]`. Auto Quest ignores the
   TK root Tasks (8798, 8814–8821).
8. **Stop conditions:** leaving the Tier's band (`tier_exit`, e.g. level 75), not enough money for
   the token (`no_money`), `max_cycles` reached, `tk-stop` (immediately; the active Task is
   resumed next time).
9. **Combat and death:** Auto Farm's combat (Rotation, potions) does the kills. On death,
   HostMonitor revives in town and TK resumes from memory. Three deaths in one cycle stop TK
   (`too_many_deaths`).
10. **Step timeout:** re-read the state and retry the step once. A second timeout stops TK
    (`step_timeout:<step>`) and records an Incident with a memory dump. Nothing is skipped.
    These Incidents are the first candidates for AI.
11. **Tests:** the decision is a pure function (state read from memory → next step), covered in
    Catch2 for every case. Then the live checks in re/notes/tk.md on account 2.
12. **Events:** `tk.started`, `tk.step`, `tk.bought`, `tk.accepted`, `tk.cycle_done`,
    `tk.stopped`.

## Live checklist (account 2)

1. Buy: hello at 14335 → `npcbuy 14311 2 1` → token in the pack, money −16000 (index base).
2. Accept consumes 14311 and gives 14326; which "Por Justiça" containers become active (decides 4).
3. Box delivery to 9426, 70 kills, timer 1200 s vs 60 min, turn-in at 14335, reward.
4. The unused containers do not fail 8815.
5. Level 75: `tier_exit` stops TK.
