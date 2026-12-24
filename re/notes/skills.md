# Skill data (elementskill.dll)

Skill data is in `elementskill.dll`, not in elements.data. The DLL exports the `GNET::ElementSkill` API (MSVC mangled names), for example:

- Static, by id: `GetName(id)` (native Chinese name), `GetType(id)`, `GetRequiredLevel(id, level)`.
- Object: `Create(id, level)`, `Destroy()`, and `InitStaticData()`, which must be called first.

## Virtual calls

The exported `U*` members are only the **base-class bodies**. Every skill overrides them, so calling the export directly returns defaults (for example mp 1, cooldown 5000).

`re/tools/skilldump.cpp` reads each method's slot from the exported base vtable `??_7ElementSkill@GNET@@6B@` and calls the object's own vtable at that slot. These slots were found and are reliable:

| Method | Slot |
|---|---|
| GetCls | 5 |
| GetCoolingTime | 6 |
| GetExecuteTime | 7 |
| GetNotuseInCombat | 20 |
| GetMpCost | 29 |

`GetTargetType`, `GetRangeType` and `GetMaxLevel` share their body with other methods (identical code folding), so their slot is ambiguous. They are not dumped.

## Dump

- Build and run under Wine (any prefix):
  ```
  i686-w64-mingw32-g++ -O2 -static -o skilldump.exe re/tools/skilldump.cpp
  WINEPREFIX=<scratch> wine skilldump.exe 'Z:\...\elementskill.dll'
  ```
- 2851 skills, trimmed into `re/data/skills.jsonl` (id, name, type, cls, req_level, mp, cooldown_ms, execute_ms).

## Values

- **Type:** 1 attack, 2 bless (self-buff), 3 curse (debuff/stun), 5 passive, 8 movement.
- **Class:** 5 = Mercenary, which matches the weapon class mask 32 = 1<<5. Class 255 = any.

## Checked live

- 1111 Ataque Contínuo: cooldown 3000 ms, the same as the live skill object `+0x14`.
- 167 Portal da Cidade: cooldown 3 600 000 ms, also the same as the live object.

## Mercenary skills up to level 30

All values are from the dump (lv = required level).

| Id | Type | lv | MP | Cooldown (s) |
|---|---|---|---|---|
| 1111 | attack | 0 | 2 | 3 |
| 1114 | attack | 3 | 3 | 8 |
| 1118 | attack | 6 | 10 | 6 |
| 1121 | attack | 9 | 12 | 8 |
| 1124 | bless (speed) | 9 | 15 | 60 |
| 1097 | bless | 14 | 26 | 60 |
| 1098 | bless | 19 | 12 | 90 |
| 1119 | attack | 19 | 15 | 15 |
| 1123 | attack | 19 | 31 | 15 |
| 1122 | attack | 29 | 105 | 8 |
| 1180 | attack | 29 | 40 | 15 |

The live character (level 9) has learned only 1111 and 167. Skills are learned at the trainer NPC.

## Skill icons (2026-12-19) [static, verified on 114 class-3 skills]
- Icon filename per skill: `elementskill.dll` export `GNET::ElementSkill::GetIcon(id)` -> GBK char*
  (e.g. "剧毒蛊.dds"). Do not derive it from the skill name: 72 of 114 class-3 names differ.
- Frame = index of that filename in `surfaces\iconset\iconlist_skill.txt` after the 4-line header
  (`32 32 19 64`: 32 px cells, 64 columns); atlas `iconlist_skill.dds` in surfaces.pck.
- Class 3: 106 resolved; 8 point to files absent from the list (1986, 1987, 2230-2235), shown
  as frame 0 (unknown.dds). Output (outside git): build/ui/icons/skill/<id>.png + index.json.

## Buffs on the character (2026-12-23)

- Host `+0x390` array, `+0x398` count: one entry of 0x12 bytes for each icon under the portrait, u16 id first — **runtime**, account 2:
  28, 40, 66 with 3 icons on screen. The other 16 bytes read 0; where the time left is kept is not known.
- The ids are those of `configs\\buff_str.txt` — **data**: 28 "HP máximo aumentado", 40 "Adiciona dano de madeira aos ataques",
  66 "Força Divina". So Inspirar (82) = 28, Presas Venenosas (155) = 40, Força Divina (83) = 66 — **inferred** from the texts.
- Live: when Inspirar ran out, max HP fell from 7259 to 5584; cast again, 28 was back and 40 was gone with Presas Venenosas out.
  Inspirar level 10 lasted about 30 min — **runtime**.
- 47 "Rugido do Tigre" is there while the Bárbaro is a tiger, and `+0x92f` stays 0 — **runtime**, account 2. Max HP 7259 -> 8934.
- `+0x378`: 6 x u32 bits of the visual effects (`GNET::VisibleState::Query(class, bit)`, `0x539990`) — **decomp**.

## Learning at a trainer (2026-12-22)

- `0x7c54b0(skill)` sends C2S `{u16 0x25, u32 9, u32 4, u32 skill}`: NPC service 9, the skill or its
  next level — **asm**. Its only caller is the confirm box of `Game_TeachSkill` (trainer dialog `0x7122b0`)
  and `Game_LearnSkill` (skill tree `0x6e94e0`), in `0x7cb9a0` — **decomp**.
- Payload verb `learnskill <skill id>`, after `npchello <npc id>`; read the outcome from the skill
  arrays. The hello is enough, as for service 1, 5, 6 and 7 — runtime, 2026-12-22, account 4: 5 of 5
  lessons, about 5 s each (125 3 -> 4, 127 2 -> 3 -> 4, 128 0 -> 1, 19 0 -> 1).
- `0x508e60(host, skill, unused)`, RET 8, is what the dialogs ask first; the verb asks it too. It looks for
  the book in the main pack (level 1 only, else 8), then calls `ElementSkill::LearnCondition` with
  `{level (or host +0x1678 if higher), spirit +0x4d8, money +0x5a0, class +0x6dc, cultivation +0x4c8,
  form +0x92f}` — **asm**.
- Results — **runtime**, the DLL called under Wine with one field short at a time: 0 may learn, 1 spirit,
  2 level, 4 class, 6 money, 7 cultivation, 9 another skill first, 11 at its top level (or replaced by a
  later skill). 8 book missing — **asm**. 10 and 12 have messages of their own, not identified.
- The host's skills: `+0x1424` (count `+0x1428`), and those of type 5, 7, 9 (passive) at `+0x143c`
  (count `+0x1440`) — **decomp** `0x508dc0`, `0x508600`; **runtime** account 4: 190 lv1 there.
- `re/data/skill-learning.jsonl` (`re/tools/skilllearn.cpp`, which gives the DLL the ids and classes): every
  skill that an NPC teaches to a player class: `rank` (cultivation needed; 20 to 22 immortal, 30 to 32 demonic),
  `needs` `[skill, level]`, `levels` `[character level, spirit, gold, book item]` from level 1. Found by asking
  LearnCondition — **runtime**. `check` is not 0 for the 15 skills it does not open; do not use those.
- Trainers — **data**: NPC_ESSENCE `+0x304` is the skill service; the services are at 0x16fcdfe in
  `elements.data`, 0x448 each: `{u32 id, wchar[32] name, u32 skill[256], u32}`. 2255 "Habilidade de
  Sacerdote": tids 2182, 2676, 4477, 4478, 4479, 6566, 7391, 7438, 7484.
