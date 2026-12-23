# Phase 0.4: Auto Farm (Mercenary, level 1 → 20, start island)

Decisions from the design session (2026-12-17). Terms: GLOSSARY.md.

1. **Name**: Auto Farm (code `farm`), distinct from the game's own Auto Cultivo.
2. **Scope (MVP)**: Mercenary class, level 1 → 20: start island up to level 14, then the
   Cidade das Tormentas island (levels 14–20, same client data). Later phases: from level 23
   the Cidade do Dragão region (~x 1300..1800, z 800..1200), the generic path. Out of scope: the
   generic 20+ path, other classes, buying potions, repairing, learning skills at NPCs.
   Out of potions → notify and stop.
3. **Where to hunt**: derived from client data, no hand-made table. Mob templates
   (level, HP, exp, aggressive) from `data/elements.data`, spawn points from
   `configs.pck/configs/coord_data.txt` (re/notes/mob-data.md) → Hunting Grounds. Candidates:
   mobs from level −3 to +2 (configurable), best estimated exp per second (walk + time to kill
   from observed damage). Too much damage taken or a death steps the band down.
4. **Skills**: a per-class rotation in the Account TOML, complete: damage, control
   (stun/slow), self buffs kept up, debuffs, heals/shields; conditions on own HP/MP, target HP,
   attackers count, buff state, cooldown. Normal attack when nothing is ready. Skill data from
   RE of the client's skill tables. Mercenary now: normal attack + skill 1111 "Ataque
   Contínuo" (3 s cooldown). Skill 167 "Portal da Cidade" (1 h) is reserved for a future
   emergency (out of potions / very low HP → town to buy potions).
   In the TOML (`[farm]`): `skills` / `auto_rotation`, or `combo` (exactly these, in order); `buffs` between
   fights, every `buff_every_s`; `guards` (shields) inside a fight, before the next attack, when HP is below
   `guard_hp_pct` (70) or `guard_attackers` (2) monsters are on the character, off cooldown and MP allowing.
5. **Recovery**: HP < 50% in combat → HP potion, MP < 30% → MP potion (thresholds/items in
   config, cooldowns respected); out of combat below 70% HP / 50% MP → meditate. No potion and
   critical HP → walk away from mobs and meditate.
6. **Loot**: potions only, and only ours (owner from memory or our last hit); items of other
   players ignored; a refused pickup goes to an ignore list (no loop); aggressive mob on the way
   → kill it first.
7. **Attribute points**: Mercenary = Full DEX. Strength needed = the highest STR requirement of
   the Mercenary daggers usable at the current level (elements.data,
   re/notes/weapon-requirements.md; e.g. level 10 → 7, 20 → 15). Below it: 4 DEX : 1 STR per
   level; at or above it: everything into DEX. First live test: 1 DEX point.
8. **Other players / safety**: never attack a mob already fighting another player; avoid paths
   near aggressive mobs above level +3; 3+ attackers → weakest first and earlier potions;
   another player hunting the same ground for > 2 min → move to an equivalent ground.
9. **Travel between islands**: the teleport stone in the inventory (use item, daily); fallback
   the teleport NPC dialog.
10. **Mode**: one per Account: `[account] mode = "gather" | "farm"`, `tcg mode farm|gather`
   switches at runtime (ends the current session). Challenge, relog, death and inventory
   handling apply to both.
Live tests of levels 1 → 8 use a new character (Account `role` changed for that test).

11. **Death**: confirm revive in the death dialog (native, back to nearest town), use the
    "recuperação de zen" recovery (RE to identify), meditate to full, walk back; band −1 for
    30 min; 3 deaths in 1 h → stop and notify. Each death records an Incident with dump.
12. **Delivery**: branch `phase-0.4`; order: data (elements.data + coord_data → Hunting
    Grounds, shown on the map) → live RE (mob HP/level/target/attacker, skills + native cast,
    use item (potions, teleport stone), teleport NPC, drop owner, attribute points, revive, zen recovery) → minimal combat (normal
    attack + 1 skill + potions) → full rotation → target choice + other players → potion loot →
    Full DEX points → death recovery; short live test per step; tag `v0.4.0`.


## Live calibration (2026-12-18, user)

- HP potion at 50% HP, cheapest first (Cura, then Recuperação).
- At or below 30% HP, with no mob attacking us: meditate until 90%. There is no other meditation inside the loop.
- Running out of potions never stops Auto Farm.
- It stops only after 3 deaths in a row (step 8). Until step 8, a death stops it.
- Mobs within 25 m of another player are not chosen. A player inside the ground for 2 min is reported (`farm.ground_crowded`).
- Stuck on a target (no damage dealt and not 1 m closer for 15 s): the target is unreachable and ignored for 5 min.
- Full DEX points (step 7): at every tick with unspent points, STR goes up to the highest Mercenary dagger STR requirement of the current level (elements.data), and the rest goes to DEX. The points are sent once and re-sent every 5 s while still unspent; after 3 sends `farm.points_failed` is reported.
- Death (step 8): revive in town (C2S 0x04), meditate to 90%, walk back. For 30 min it uses a level band of +2 instead of +3. It stops after 3 deaths with fewer than 5 kills between them.
- Automatic Hunting Ground: checked once per level between fights. The current ground's level is the level of the spawn cluster nearest its center. When that is ≥2 below the character, it moves to the nearest candidate with mobs at +1 (otherwise 0 to +2), scored as distance + 150 m when not at +1. Candidates are non-aggressive, not elite, have ≥3 points, and are within 800 m. The new radius is the cluster radius + 15 m (minimum 40). Island 1 has no grounds for levels 14–15, so it stays where it is (island travel comes later).
