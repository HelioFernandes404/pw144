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
