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
4. **Sub-task choice (5 "Por Justiça" containers).** Settled live: the player picks one at the
   envoy ("Missão" → "Castigo e Louvor" → one of five monsters), and only that container becomes
   active. TK accepts the container id (`taskaccept 8837+k`), never the root (refused: "Missão não
   disponível"). Choice: `[tk] variant` (monster tid), else the monster spawn nearest the box NPC
   (9426); for 70–74 that is the Rato Infernal Ressuscitado (8838), ~220 m from the Líder. The
   reward of the root is the same whatever the choice (81000 exp, 16200 SP, 42871 x2).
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

## Live run log (account 2, 2026-12-21)

1. Run 1 (16:05Z): the takeoff stalled under the envoy's wooden deck (`climb_stalled`); the
   ground route left the character under/next to the deck. Fixed in 1f4441d (air hop, climb clear).
   The "flicker" while climbing = holding up against the deck's underside. Flicker during the
   cruise: not explained yet.
2. Run 2 (16:17Z): the buy works. `npcbuy 14311 2 1` put token 14311 in the pack (money
   44782 -> 28782: price 16000, index 2 confirmed). Accepting 8815 with `taskaccept 8815` was
   refused twice ("Missão não disponível" in chat) -> `step_timeout:accept`.
   - NPC 14338 task-out service (elements.data 0x150be66, "Enviado de Prêmio e Castigo") lists
     8798, 8814, 8815, 8816 and the containers 8837..8841; no storage id (zeros).
   - Finished list: no task in 8790..8960 (never done; not a daily limit).
3. The user's manual flow (in progress): at the envoy, "Sinal de Prêmio e Castigo" opens a
   shop-like window with tabs ("aba ..."), one per level band; buy the item of the band (70-75).
   To capture next: which tab/item, what becomes active, whether the item is then used or the
   task starts by itself. A Payload send hook (log of `send_game_data` 0x8c1040) would capture
   the exact packet the Client sends.
4. Manual accept (user, 16:26Z): token bought in the shop window, then "Missão" → "Castigo e
   Louvor" → five monsters to choose. Chose Chefe sem Cabeça: active = 8815, 8837 (Por Justiça),
   8948 (box), 8842 (kill 7008 x70), 8847 (wait). Only the chosen container is active. TK resumed
   it from memory (`tk-start`): box step to 9426.
5. Flight (16:30–17:00Z): the old `fly` posted ECMSG 0x170 locally; the server rolled the
   position back (the flicker). Now `host_cmd_fly` 0x4e3340 (server-authorized takeoff): 60 m
   climb and straight cruise, 0 rollbacks. TK flies first (`fly_min_m = 30`,
   `fly_altitude_m = 60`). Farm lands before fighting; `Navigator::cancel` lands.
6. Kills (17:17–17:44Z): user's WB combo (`[farm] combo`), 70/70 Chefe sem Cabeça, no deaths.
7. Turn-in (17:44–19:02Z): the envoy stands on a roofed deck over water. Hops from 60 m landed on
   the roof and slid into the water; takeoff from under water was refused. Fixed: hop arrive
   1.5 m, swim up and retry takeoff, hop level with the NPC (+2.5 m) under the roof.
   **19:02Z: cycle 1 done, +81000 exp** (`tk.cycle_done`), then `max_cycles` stop.
8. Login: four relogins blocked by the "Troque sua senha" reminder (`Win_PwdHint`); the Daemon now
   sends its IDCANCEL during login; the next login took 27 s (not proven it was the fix).

Still open: automatic buy + accept of the Rato container (cycle 2; needs money), real wait timer
(this cycle's wait had run out during the relogins), re-accept cooldown, `tier_exit` at 75.
