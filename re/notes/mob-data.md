# Mob data: templates, spawn points, live objects

Build 2457, offline analysis of the original install (no live process). Tags: **[verified]** =
decoded from the file / read from disassembly; **[hyp]** = inference, check live.

## 1. Templates: `data/elements.data`, MONSTER_ESSENCE

File: `The Classic PW 1.4.4/data/elements.data`, 48 425 682 bytes, MD5
`8caf00d0662d0ca9e94815c3457c3a96`. Header [verified]: `u16 version = 0x91 (145)`,
`u16 sig = 0x3000`, `u32 timestamp = 1503977908` (2017-08-29). Then the usual Angelica list
sequence (`u32 count` + fixed-size records; list 0 = EQUIPMENT_ADDON, count 2992).

MONSTER_ESSENCE list [verified]:

- `u32 count = 5444` at file offset `0x8af15e`; records start at `0x8af162`, **stride 1664
  (0x680)**; ids 16..52088, all unique.
- The next list (at `0x1152b62`) is NPC_TALK_SERVICE (`count 102`, `{id, name[32] ...}`), the
  standard successor of MONSTER_ESSENCE (list index 38 in the standard order [hyp]).
- The offset is only valid for this MD5. To relocate after a data update: find a known monster
  name (UTF-16) and walk ±1664 while `0 < id`, `0.01 < size@+528 < 100`, `0 <= level@+544 <= 200`;
  the `u32` before the first record equals the count.

Record layout (offsets inside the 1664-byte record; strings UTF-16LE NUL-padded):

| Off | Type | Field | Status |
|---|---|---|---|
| 0x000 | u32 | id (tid, = `npc.tid` in memory) | verified |
| 0x004 | u32 | id_type (MONSTER_TYPE id; 61 distinct in Floresta lists) | verified |
| 0x008 | wchar[32] | name | verified |
| 0x048 | wchar[16] | element code as text ("0".."5", "" = none) | verified (values) |
| 0x068 | wchar[16] | element text, e.g. "R-Água V-Terra" (resist / weak) | verified |
| 0x088 | u32 | faction mask | hyp |
| 0x08c | u32 | monster_faction mask | hyp |
| 0x090 | char[128] | file_model (GBK, `Models\NPCs\...`) | verified |
| 0x110 / 0x190 | char[128] ×2 | gfx short / gfx short hit | verified (GFX paths) |
| 0x210 | f32 | size | verified (sane) |
| 0x214 | f32 | damage_delay | hyp |
| **0x218** | u32 | **id_strategy**: 0 melee (1900), 1 ranged physical (213, e.g. Besteiro Rato Infernal, Lacaio Minotauro), 2 caster (232, e.g. Goblin Adepto do Fogo), 3 melee with a 4.6 m reach (2097), 4 stationary sentinel (167, Cacto Espinhoso Sentinela), 5 runs away (89, Lebre), 6 training stake (90), 7 guard tower (656) | verified (distribution + names, 2026-12-21); 3 = "melee that also casts" is hyp |
| 0x21c | u32 | role_in_war | hyp |
| **0x220** | i32 | **level** | verified |
| 0x224 | i32 | unknown (0..150; not plain show_level) | ? |
| 0x228 | u32 | id_pet_egg_captured | hyp |
| **0x22c** | i32 | **life (max HP)** | verified |
| 0x230 | i32 | defence | verified (sane) |
| 0x234 | i32[5] | magic defences (metal, wood, water, fire, earth) | hyp (order) |
| 0x248 | u32 | immune_type | hyp |
| **0x24c** | i32 | **exp** | verified |
| **0x250** | i32 | **skillpoint (spirit)** | verified |
| 0x254 / 0x258 | i32 | money_average / money_var | hyp |
| 0x25c | u32 | short_range_mode (0/1) | hyp |
| 0x260 | i32 | sight range (int, 7..60) | hyp |
| 0x264 | i32 | attack (accuracy) | hyp |
| 0x268 | i32 | armor (evasion) | hyp |
| 0x26c / 0x270 | i32 | damage_min / damage_max | verified (sane) |
| 0x274 | {i32,i32}[5] | magic_damage_ext | hyp |
| **0x29c** / 0x2a0 | f32 | **attack_range** (median: strategy 0 = 2.0 m, 1 = 14 m, 2 = 2.0 m (casts), 3 = 4.6 m) / attack interval (2.0..8.35) | 0x29c verified (distribution, 2026-12-21); 0x2a0 hyp |
| **0x2b8** | u32 | **is_aggressive** (only 0/1 across all 5444; 3759 aggressive) | verified (distribution) |
| 0x2bc / 0x2c0 | u32 | faction ask_help / can_help masks | hyp |
| 0x2c4 / 0x2c8 | f32 | aggro_range / aggro_time | hyp |
| 0x2cc | u32 | inhabit_type (0 ground, 1/2 water/air) | hyp |
| 0x2d0 / 0x2d4 | u32 | patrol_mode / stand_mode | hyp |
| 0x2d8 / 0x2dc | f32 | walk / run speed | hyp |
| ~0x4c4.. | {u32 id, f32 p}[] | drop table (item ids + probabilities) | hyp |

Element code ↔ text seen: 0/"" none, 1 R-Metal V-Fogo, 2 R-Mad. V-Metal, 3 R-Água V-Terra,
4 R-Fogo V-Água, 5 R-Terra V-Mad.

The exe embeds the type name (`UserDataConstHolder<MONSTER_ESSENCE>`, Wiki monster dialogs), and
elements is reachable in memory via `game+0x224` (see map-materials.md) [hyp for monsters].

## 2. Spawn positions: `configs.pck` → `configs\coord_data.txt`

- **No `npcgen.data` in the client** (server-side file). `maps/*/precinct.clt` (named areas +
  revive points, "Element pricinct file") and `region.clt` are zones, not spawns.
  `maps/world/world_targets.txt` (UTF-16) is the teleport/landmark list
  (`id "name" world "x,y,z" domain`), not mobs.
- `configs\coord_data.txt` (in `configs.pck`, 1 845 266 bytes, GBK, tab/space separated) is the
  spawn coordinate table [verified format]:
  header `ID 地图编号 换算后X坐标 换算后Y坐标 换算后Z坐标`, rows `tid map x y z` (world metres,
  same frame as host `+0x3c`; map = `world` or instance dir `aNN`). Lines starting with `#` / `//`
  are comments. 46 248 rows; 33 389 are MONSTER_ESSENCE tids (17 398 in `world`); the rest are
  Mine tids (e.g. 3074, 3079 from `mines.tsv`) and NPCs.
- Loaded by `CECGame::LoadObjectCoord` `0x4b82f0` (string `Configs\Coord_data.txt` `0xde6da0`,
  caller `0x4b3540`, game init) [verified]. Used for coordinate hyperlinks / Wiki monster
  "show location" and probably the world-map monster checkbox `Chk_MapMonster` [hyp]. So map mob
  icons are client data, not a server packet like the Mine list [hyp]. Positions are the static
  spawn points known when the client was packed; the server's real npcgen may differ [hyp].
  In-memory container filled via `0x4ba700` not mapped.

### Floresta / start island (world, x 2000..3100, z -3500..-2650) [verified decode]

tid, name, level, HP, exp, sp, aggressive, element, #points, bbox:

| tid | name | lv | hp | exp | sp | ag | elem | n | x | z |
|---|---|---|---|---|---|---|---|---|---|---|
| 25079 | Inseto Filhote Aquático | 1 | 29 | 6 | 4 | 0 | água | 28 | 2367..2547 | -3485..-3283 |
| 25080 | Pequeno Caranguejo-Eremitão | 1 | 29 | 6 | 4 | 0 | água | 30 | 2241..2543 | -3480..-3283 |
| 25081 | Crustáceo de Tesoura | 2 | 71 | 11 | 5 | 0 | água | 20 | 2241..2441 | -3480..-3300 |
| 25082 | Inseto Aquático | 3 | 124 | 16 | 6 | 0 | água | 19 | 2261..2529 | -3397..-3267 |
| 25083 | Camarão Venenoso | 3 | 124 | 16 | 6 | 0 | madeira | 29 | 2261..2529 | -3417..-3267 |
| 25084 | Capangas de Monstros de Peixe | 4 | 172 | 22 | 7 | 0 | água | 15 | 2210..2449 | -3327..-3220 |
| 25085 | Mãe do Espírito Maligno | 4 | 172 | 22 | 7 | 0 | água | 21 | 2218..2449 | -3311..-3220 |
| 25050 | Capitão dos Homens Peixe (boss) | 4 | 423 | 23 | 7 | 0 | água | 1 | 2248 | -3317 |
| 25087 | Tartaruga de Boca de Leão | 5 | 245 | 26 | 8 | 0 | terra | 17 | 2274..2445 | -3148..-2986 |
| 25086 | Caranquejo de Ondas Geladas | 5 | 245 | 27 | 8 | 0 | água | 19 | 2255..2467 | -3148..-3024 |
| 25090 | Velho Inseto do Pântano | 6 | 248 | 32 | 9 | 0 | água | 16 | 2298..2457 | -3033..-2861 |
| 25088 | Inseto de Pedra | 6 | 248 | 34 | 9 | 0 | água | 7 | 2186..2218 | -3000..-2804 |
| 25089 | Caranguejo Aranha | 6 | 248 | 32 | 9 | 0 | madeira | 8 | 2180..2222 | -3053..-2804 |
| 25091 | Raia Filhote | 7 | 297 | 37 | 10 | 0 | metal | 12 | 2343..2457 | -2907..-2776 |
| 25092 | Sereia Fantasma | 7 | 297 | 39 | 11 | 0 | água | 13 | 2301..2455 | -2922..-2745 |
| 25093 | Cão Devorador de Ossos | 8 | 380 | 42 | 11 | 0 | none | 12 | 2676..2894 | -2820..-2715 |
| 25094 | Pássaros Devoradores dos Mortos | 8 | 380 | 42 | 11 | 0 | none | 12 | 2676..2894 | -2860..-2715 |
| 25095 | Caranguejo de Aranha Terrestre | 9 | 475 | 47 | 12 | 0 | terra | 9 | 2701..2940 | -2876..-2802 |
| 25096 | Shura Filhote | 9 | 475 | 47 | 12 | 0 | metal | 9 | 2701..2940 | -2908..-2830 |
| 25108 | Medusa Invocadora de Demônios | 9 | 475 | 47 | 12 | 0 | água | 11 | 2325..2452 | -2946..-2768 |
| 25097 | Caçador de Alma | 10 | 582 | 52 | 13 | 0 | fogo | 10 | 2701..2928 | -2882..-2802 |
| 25098 | Besta de Garra de Aço | 10 | 711 | 51 | 13 | 0 | metal | 8 | 2680..2796 | -3055..-2905 |
| 26833 | Grupo de Peixe de Ossos | 10 | 569 | 58 | 15 | **1** | água | 2 | 2089..2090 | -2964..-2953 |
| 25099 | Sacerdote Invocador de Demônios | 11 | 701 | 57 | 14 | 0 | none | 10 | 2796..2937 | -3110..-2908 |
| 25100 | Mulher Sem Coração | 11 | 701 | 57 | 14 | 0 | metal | 9 | 2796..2929 | -3110..-2908 |
| 25101 | Besta Tatu | 12 | 782 | 62 | 15 | 0 | terra | 11 | 2695..2852 | -3183..-3071 |
| 25102 | Raia de Trovão | 12 | 782 | 62 | 15 | 0 | metal | 11 | 2699..2852 | -3183..-3043 |
| 25103 | Caranquejo Mutante | 13 | 864 | 70 | 17 | 0 | madeira | 9 | 2677..2768 | -3323..-3221 |
| 25104 | Inseto de Coral | 13 | 864 | 70 | 17 | 0 | água | 8 | 2662..2734 | -3323..-3229 |
| 25105 | Peixe de Osso | 13 | 1056 | 69 | 17 | 0 | água | 9 | 2772..2957 | -3352..-3167 |
| 25106 | Homem Monstro Violento | 14 | 1013 | 72 | 17 | 0 | metal | 1 | 2661 | -3300 |
| 26024 | Dente do Mar | 23 | 58680 | 696 | 156 | **1** | água | 1 | 2941 | -3400 |

Also present: level-1 ambient critters (36 HP, 0 exp: fish, birds, starfish, frog, 24900..24912,
27006..27014), leaders/bosses 25051..25060 and 25109 (1 point each, ~2.5x HP, ~2x exp), 25865
(lv60 event) and 25111 (lv150, 1 000 000 HP, unnamed). Sample points: 25080 (2474,-3474),
(2519,-3460), (2521,-3402); 25093 (2828,-2807), (2894,-2759), (2857,-2766).

## 3. Live objects (from symbols.toml + RTTI)

[verified, symbols.toml]: `npc_man = u32(world + 0x20)`; same hash-table walk as the matter
manager is the obvious guess [hyp: `buckets +0x1c`, `count +0x28`, nodes `{next, obj, key}`].
Object: `kind u32 @ +0xb4 == 6` (NPC/monster), `id u32 @ +0x118`, `tid u32 @ +0x11c`
(= MONSTER_ESSENCE id), position vec3f `@ +0x3c`.

RTTI vtables [verified from `/tmp/re/vtables.json`]: `CECMonster 0xdef3ac`, `CECNPC 0xdef64c`,
`CECNPCServer 0xdefa58`, `CECNPCMan 0xe221b8` (second vftable `0xe221e8`), `CECMatterMan
0xe22170`. So `vtable == 0xdef3ac` ⇒ monster, `0xdefa58` ⇒ service NPC; or look the tid up in
MONSTER_ESSENCE [hyp, not checked live].

Level / current HP / max HP in CECNPC: **see re/notes/combat-natives.md** (static: level `+0x124`,
cur HP `+0x12c`, max HP `+0x178`, target id `+0x1fc`); the community guesses below are wrong.
Old text: Community 1.4.x tables put them right after
`tid` (level ≈ `+0x120`, cur HP ≈ `+0x128`, max HP ≈ `+0x168` here, given this build's id/tid
are 4 bytes lower) [hyp, unverified]. Check live: a full-HP mob should show
`cur == max == MONSTER_ESSENCE.life` and level == `+0x220` of its record.
