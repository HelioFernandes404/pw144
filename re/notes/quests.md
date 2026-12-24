# Quests (tasks): templates, active list, NPC services (build 2457)

Groundwork for Auto Quest. `[v]` = confirmed live on account 1 (Heliox, lv 12); `[d]` = read from
the decompiled code only; `[hyp]` = hypothesis.

## Objects

```
game    = u32(0x010a7bcc)
host    = u32(u32(game + 0x1c) + 0x28)
tasks   = u32(host + 0x1400)          # CECTaskInterface, vtable 0xe2db50 [v]
active  = u32(tasks + 0x08)           # ActiveTaskList buffer, 0x15e8 bytes [v]
finished= u32(tasks + 0x0c)           # finished-task list, 0x4000 bytes [d]
tmplman = u32(game + 0x228)           # ATaskTemplMan; templates hashed at +0x1c [d]
```

- `CECTaskInterface::Init` `0x91d2b0` allocates the five buffers (`+8` 0x15e8, `+0xc` 0x4000,
  `+0x10` 0x3afc, `+0x14` 0x2800, `+0x18` 0x400) and loads `data\task_npc.data` [d].
- `tasks + 4` = host. Vtable `+0x1c` (`0x57ce60`) returns `[this+8]` (the active list) [d].
- `ATaskTemplMan::GetTaskTemplByID(id)` `0x92d3a0` (thiscall, ecx = tmplman) [d].

## Active list (`active`) [v]

- `u8 count` at `+0`.
- Entries of 0x20 bytes from `+0x8`; entry *i* at `active + 8 + 0x20*i`:

| Offset | Field |
|---|---|
| +0x00 | u16 task id |
| +0x02 | u8 parent index (0xff none) |
| +0x03 | u8 previous sibling |
| +0x04 | u8 next sibling |
| +0x05 | u8 first child |
| +0x06 | u8 state [hyp] |
| +0x07 | u32 accept time, unix [v] (see [quest-awards.md](quest-awards.md)) |
| +0x0d | u32 ATaskTempl* (unaligned) |
| +0x15 | u16[] kill counters, one per wanted monster [d] (`0x91da20`) |

Live: 4 entries — 20475 "Habilidades Produção" (child 20489 "Visitando o Ancião") and 20501
"Guia de Cultivo Espiritual" (child 20504 "Astuto de Hades").

## Templates (`ATaskTempl`, 0x830 bytes)

`data\tasks.data`: header `{u32 0x93858361, u32 version 0x7c, u32 count 11063}` then `count`
u32 file offsets. `0x92ceb0` loads each with `0x92b130` → `0x929860`, which `fread`s a packed
0x436-byte fixed block straight into `template + 4`. **File offset of a fixed field = template
offset − 4.** Strings are UTF-16 XOR'ed with the low 16 bits of the id; the loaded template holds
them decoded.

| Template offset | Field |
|---|---|
| +0x00 | vtable `0xe2e0ac` [v] |
| +0x04 | u32 id [v] |
| +0x08 | wchar[30] name (decoded) [v] |
| +0xf2 | u32 giver NPC tid [hyp] (0 on sub-tasks) |
| +0xf6 | u32 deliver NPC tid [v] (20489 → 25122 Ancião, 20504 → 24970 Astuto de Hades) |
| +0x130 / +0x134 | count / array (0x10 each, first u32 = monster tid): kills that give contribution in a public quest stage [v], [public-quest.md](public-quest.md) |
| +0x343 | u32 method [v]: 3 = talk to NPC (both "visit" sub-tasks); 0 on the parents; 0x10/0x11 special-cased in `0x91f090` |
| +0x182 / +0x186 | items given on accept: count / array of 0x11 bytes `{u32 item, u8 common, u32 count, f32 probability, i32 period}` [v] (20128 gives 25152) |
| +0x198 / +0x19c | prerequisites: count / u32[] of task ids [v] (20070 needs 20067 and 20068: the server refused it) |
| +0x204 / +0x208 | classes that may take it: count (0: all) / u32[8] class ids [v] (server: {6, 7} accepted from a priest, 736 with {3, 4} refused); file: 959 of 11063 set, mostly the race pairs {0, 1} {2, 5} {3, 4} {6, 7} {8, 9} |
| +0x35b / +0x35f | items wanted (method 2): same layout as the given ones [v] (20147: 24945 x4; 24755: 20582, 20595 at stride 0x11) |
| +0x37f / +0x383 / +0x387 | method 4 sites: array of `f32[6]` min/max boxes, count, world id [d] (`0x920249`; 20199: x 2640..2695, z -3285..-3214) |
| +0x550 / +0x558 / +0x55c | parent / next sibling / first child `ATaskTempl*` [v] (20128 -> 20195 -> 20196) |
| +0x353 / +0x357 | monsters wanted: count / array of 0x1e bytes `{u32 monster tid, u32 count, u32 drop item, u32 drop count, u8 common item, …}` [d] |

Kill progress (`0x91da20`, logs "TC144 quest targets"): if drop item is 0 the entry's u16 kill
counter is compared with the count; otherwise the inventory count of the drop item
(`tasks->vtbl[0x4c]` task items / `vtbl[0x50]` common items) is.

## NPC services (C2S through `send_game_data` `0x8c1040`) [d]

| Sender | Packet | Meaning |
|---|---|---|
| `0x51ef00(u32 nid)` | `{u16 0x23, u32 nid}` | NPC hello (opens the service session) |
| `0x4e56d0(u32)` | `{u16 0x24, u32}` | NPC get content [hyp] |
| `0x681b10(task, storage, refresh)` | `{u16 0x25, u32 7, u32 12, task, storage, refresh}` | accept task |
| `0x5aad10(task, choice)` | `{u16 0x25, u32 6, u32 8, task, choice}` | return (deliver) task, award choice |
| `0x91e620(buf, len)` | `{u16 0x31, u32 len, buf}` | task notify (CECTaskInterface → server) |

`0x686910` is the NPC dialog command handler: service `0x80000006` sends accept with the
dialog's task id, `0x80000007` builds the award (`0x927010`) and sends return with choice 0 when
there are fewer than 2 choices, else opens the award dialog (`0x5aae60`, "Rdo_Award%d").

## Talk returns: stand still first (live 2026-12-18)

- Method 3 needs nothing before the return: the Client's can-finish check `0x6061e0` answers true
  for it, and the periodic check `0x91fe00` skips it (`0x920226`).
- The same hello + return (choice 0) was refused when the hello went out on entering the 3 m
  range, still walking, and accepted in 0.4 s with the character standing (20485: +150 exp). With
  a 1 s stand-still before the hello the engine delivered 20489, 20504, 20482 and 20476 and
  accepted 20476, all at the first try. Accepts had been refused the same way.
- Award `+0x0d` = u32 next task of the chain: 20482 -> 20483, 20485 -> 20486 (20486 became active
  by itself on delivery). 20486 is method 2 (collect).
- Service `0x80000008` sends `{u16 0x25, u32 8, u32 4, u32 task}`; meaning unknown.
- Task notify is vtable slot `0x194` (`0x91e620`): `{u8 type, u16 task, ...}`, 1 = check finish,
  3 = reach site.

## NPC positions

- `configs.pck` → `configs\coord_data.txt` has `tid map x y z` rows for NPCs too (25122 Ancião:
  world 2573.5, 254.7, -4069.3). This is the source to use.
- `data\task_npc.data`: `{u32 size, u32 stamp, u16 1, u16 count}` + `count` × `{u32 npc tid,
  i16 x, i16 z, i16 y, u16 ?}`; only 1572 older NPCs (no TC144 ones like 25122).

## Movement caveat

`auto_move_xyz` with the host's own height stalled at a cliff; with the NPC's height (from
coord_data) it found another route but stalled again at (2662, -3451) near "Torre Escamas de
Tubarão". The tracker's own link uses `CECTracedTaskNPC` / `CECHPWorkTrace` (not yet looked at).

`maps\world\movemap\r8_9-c6_6-l0.prmap` explains it: header `{u32 1, u32 size, u32 row bytes
0x80, u32 rows 0x800, u32 width 0x400, u32 height 0x800, f32 cell 1.0}`, then 1 bit per 1 m cell,
row 0 = **south** edge (z = -4608; corrected below), column 0 = x 2048. Region r8–9 c6 holds **two islands**: the
Heliox's hunting island (north) and the one with the Ancião and Astuto de Hades (south), with sea
between. Walking cannot reach them; the route needs a transport NPC (service not yet mapped).

## Live results (2026-12-18)

- Payload verbs `npchello <nid>`, `taskaccept <task>`, `taskreturn <task> <choice>` send the
  packets above. Hello + accept of 20126 at 24979 (nid 0x8010cd73, ~5 m away) added it to the
  active list; from ~80 m the server answered "Serviço não disponível".
- The hello opens `Win_NPC`; while it is open the character does not move. `OnCommand(Win_NPC,
  "IDCANCEL")` closes it and walking works again.
- Kill-task drop items go to the **task pack** `host + 0xfa0` (same CECInventory layout as the main
  pack, read by `tasks->vtbl[0x4c]` = `0x91e510`). 20126 lists drop item 20675 with count 0; with 5
  in the task pack the return succeeded (+ level 12 → 13).
- Wanted-monster entry confirmed: `{u32 tid 25102, u32 count, u32 drop item 20675, u32 drop
  count, u8 common, f32 probability 1.0, …}`.
- Level band: template `+0x14e` / `+0x152` (file offsets 0x14a / 0x14e).
- Auto Quest end to end: delivered 20126, accept of 20093 refused (prerequisite), accepted 20127
  and hunted its monster 25101.

## Movemap islands (Auto Quest reachability)

`maps\world\movemap\r<a>_<b>-c<c>_<d>-l0.prmap`: the name gives the 1024 m blocks it covers
(rows a..b, columns c..d): west edge `x = c * 1024 - 4096`, north edge `z = 5632 - a * 1024`
(r8_9-c6_6 → x 2048, z -2560, as measured). Bits are **LSB first** (fewer, coherent components:
335 vs 461 with MSB). 4-connected labelling of r8_9-c6_6 gives the Heliox's island (299 057
cells: village, 25101/25102/25106 spawns) and the Ancião/Astuto island (334 454 cells). NPC spots
may sit on unwalkable cells (the Ancião's has none within 6 m), so lookups snap within 15 m.

**Correction (2026-12-18): rows run south to north.** Fitting 3855 positions the Heliox stood on
(snapshots) against the grid: row 0 at the north edge matches 51 % of them (chance), row 0 at the
**south** edge 90 % (the rest are within the 15 m snap). With that orientation the village
(2300, -3071 and 2877, -2941), the hunting grounds and the wall-blocked spot (2517, -3062) are one
island (334 555 cells, 8-connected), the Ancião (2573.5, -4069.3) is still on another. The earlier
"Heliox island 299 057 cells" was the mirror image. `MoveRegion::route` runs A* on this grid
(8-connected, no corner cutting) to walk around walls the client's navigator stalls at.
Points in another region file count as another landmass. `game::MoveMap` (core/game/movemap.h).

## Teleport (NPC transmit service) — packet known, not usable yet

- `elements.data` NPC_ESSENCE (stride 0x370): `+0x30c` = id of the NPC's transmit service
  (Teleportador Yang Mingyu 25812 → 26176); `+0x2f8` / `+0x2fc` = task out / task in services
  (Oficial de Transporte Changqing 24978 → 25006 / 25033, no transmit).
- NPC_TRANSMIT_SERVICE record: `{u32 id, wchar name[32], i32 count, {u32 waypoint, i32 fee,
  i32 level}[]}`; 26176 "Serviço de Teletransporte" = 7101 (200), 7901 (1000), 7902 (1000).
- `CDlgWorldMap` travel (`0x7374a0`, dialog `Win_WorldMapTravel`) sends C2S
  `{u16 0x25, u32 5, u32 4, i32 index}` (GP_NPCSEV_TRANSMIT = 5, index into that list). Constants
  agree with the PW enum: heal 4 (`0x8000000a` in the NPC dialog), transmit 5, task return 6,
  accept 7, learn 9. Payload verb `transmit <index>`.
- Live (Heliox at the village, after `npchello` 0x8010cda0): indexes 0, 1 and 2 all answered
  "Serviço não disponível". The dialog lists only waypoints the character has activated, so the
  server likely refuses unvisited ones; the other island is not reachable this way yet.
- `moveto` with the NPC's height (from coord_data) sent the character **flying** ("Navegador",
  altitude 25) to that height; use the host's height for ground moves.

## Task catalog in memory, rewards and kind (2026-12-18)

- **Template table**: `ATaskTemplMan* = [[0x10a7bcc] + 0x228]` (the game object; `0x91d2b0`
  loads it with `0x92ceb0`). At +0 a hash map `{.., u32 count @4, node** buckets @0xc, u32
  bucket_count @0x18}`; node `{next, u32 id, ATaskTempl*, hash}`, bucket = `id % bucket_count`.
  Live: 11140 entries, 12289 buckets. Every task (top and sub) can be looked up by id, without
  parsing the variable part of `tasks.data`.
- **Reward**: `template + 0x408` → AWARD_DATA (0x10d bytes, `0x928bd0` reads it right after the
  fixed block; `+0x40c` is the failure award). `+0` gold, `+4` exp — live: 20072 "Tartarugas"
  award 840 exp, character +840; 20073 award 855, +855.
- **Kind**:
  - `+0x49` type (< 13), `+0x4d` time limit in seconds (0 = none; 983 tasks).
  - `+0x6d` number of time windows (0 = any time; 647 of 11,063 tasks have one). Source: tasks.data layout, and one runtime case
    (2026-12-23): 27863 has 1 and the server refused it with "Tempo decorrido da missão está incorreto" while the Daemon called it
    available; ten accepted Tasks have 0. The windows themselves are not decoded: `hypothesis`.
  - `+0x2c1` count of TEAM_MEM_WANTED (0x24-byte entries, read when byte `+0x2a3` is set):
    > 0 = party required (440 tasks). `+0x2a3` alone is "can be shared with the party": solo kill
    tasks Heliox delivered have it set.
  - `+0x343` method in the file: 0 container (2949), 1 kill (1362), 2 collect items (1199),
    3 talk (721), 4 reach site (318), 5 wait/other (4472), 10, 12, 14. No escort method (8)
    in this file.
- **Bosses** have no flag in MONSTER_ESSENCE we could find; the planner uses the HP ratio to
  the median HP of the same level (elements.data): ≥ 10× boss (57 monsters lv 1–40, e.g.
  "Pahana" 36×), 2–10× elite.

## Steps, sites and item sources (2026-12-18)

- Method 0 tasks are containers: the steps are the child templates, done in order. The award is the
  parent's; steps award 0.
- A method 4 step closes by itself: the periodic check `0x91fe00` compares the host's position with
  the site boxes (not sooner than 60 s after `[0x10a8558]`) and notifies the server.
- Method 2 steps may only ask for an item given on accept (20128: show 25152 to three NPCs).
- 24945 "Alma Sólida da Fênix" (20147 asks for 4) is in no MONSTER_ESSENCE drop list and in no other
  item or mine record of elements.data: its source is server side, unknown. Such tasks are rejected
  as `item_source`.
- Mines of the profession tasks need the shovel 3073 (Pá).

## Activated waypoints and waypoint table (2026-12-19)
- [static, dis.txt] Host (vtable 0xdeaec0) **+0x147c** = u16 list of activated waypoint ids:
  +0x147c list vtable 0xdeb0a8, +0x1480 `u16*` data, +0x1484 count, +0x1488 capacity,
  +0x148c grow step (ctor 0x4fa92d, dtor 0x4fb44f).
- Filled by the host message handler 0x4f1bf0: msg 0xb4 = list at login `{u32 count, u16 ids[]}`
  (0x4f1ea5..0x4f1ed4); msg 0xb3 = one activated `u16 id` (0x4f1c4e..0x4f1c83). Both call
  0x73a9a0, which adds the ids to the world map dialog (host dialog +0x1100, map at dialog+0x40),
  used by travel 0x7374a0 and NPC transmit 0x738a01.
- Waypoint table (global vector begin 0x10baa30, end 0x10baa34): entries 0x58 bytes
  `{u32 id; wchar name[32]; u32 world_id @0x44; float x,y,z @0x48; i32 domain @0x54}`, loaded by
  0x89f7b0 from `maps\world\world_targets.txt` (plain file in the client folder). Live: 92 entries.
- [live, account 3] 73 activated: all 62 of world 1 (1001 Vila Nevada .. 7902 Acampamento Quebra
  Onda; 3501 Cidade das Feras at (-1479, 988)), and world 137 ids 9011-9014, 9021-9023, 9032-9035.
  Not activated: 9036-9054 (worlds 161, 163, plus 9044/9045/9046 in world 1). The user says
  everything is unlocked: those 19 are probably not in use on this server (unconfirmed).
- Open: whether the C2S transmit index counts the dialog list or the NPC service list (0x7374a0
  partly read).

## Teleporters (2026-12-19) [static; re/data/teleporters.json]
- NPC_ESSENCE table: count 3591 at elements.data 0x175aed2, stride 0x370. +0x2d8 = the NPC's own
  waypoint, +0x30c = transmit service. NPC_TRANSMIT_SERVICE: count 101 at 0x170d7ba, stride 0x1cc,
  count @0x44, `{u32 waypoint, i32 fee, i32 level}[]` @0x48.
- Ids such as 2950 "Teleportador Selvagem" are TASK service records that reuse the NPC's name
  (NPC +0x2f8/+0x2fc), not NPCs: that is why they read no transmit service.
- NPC positions: `configs.pck` -> `configs\coord_data.txt` (GBK, rows `tid map x y z`, every NPC),
  loaded by 0x4b82f0 into a map at 0x10a99c4. `data\task_npc.data` holds quest NPCs only
  (`{u32 size, u32 ts, u16 ver, u16 count}` + 12-byte `{u32 tid, i16 x, i16 z, i16 0, u16 ?}`).
- 47 teleporters with a transmit service, each 2-40 m from its own waypoint. Cidade das Feras:
  Kergan tid 2202 at (-1482, 976), service 2919 (2101 Espadas 1000, 5201 Plumas 1000, Dragão
  3801/3802/3803 3000, 3701 200, 4401 200, 4301 200, 4201 5000, 7901 1000, 6802 1000, 7001 10000).
- [live, account 3, 2026-12-19] **Teleport works.** At Kergan (runtime id 0x80108d8e, 3 m away):
  `npchello 0x80108d8e`, then `transmit 5` -> landed at (-1704, 220, 98) = 4301 Vila da Ponte
  Quebrada, money 12352 -> 12152 (fee 200). Index 5 of service 2919 is 4301: **the C2S index is
  the index into the NPC's transmit service list** (data order), not the dialog list.
  Money: host +0x5a0 (cap +0x5a4 = 2e9) read live as 12352.
- [live, 2026-12-19] Village teleporter 4172 (runtime 0x80109b08, 2 m away): `npchello`, 2 s,
  `transmit 0` -> Cidade das Feras (-1480, 988), money 12152 -> 11952. The same pair failed from
  the Navigator (hello sent the tick the character stopped, transmit 1.5 s later): it now waits
  1 s stopped before the hello, 2.5 s before the transmit, and sends it twice.
- [live, 2026-12-19] Navigator, from Cidade das Feras to the ground at (2895, -3065), 5943 m:
  Kergan 2202 -> 7901 Tormentas, then 25533 -> 7102 (2879, -2932), 20 s for both, fee 1200.
  The 133 m walk left from 7102 stalled at the landing (wall/hole), the advisor got it out.
- Open: the third field as a level.

## Castigo e Louvor (TK) and task template additions (2026-12-19)

Full TK task tree, token prices, NPC coords and the NPC shop buy packet are in
[tk.md](tk.md). Template fields added after decoding `0x929860`/`0x9225b0`/`0x6061e0`:
`+0x170/+0x174` = items required to accept (checked by `0x9225b0`, error 9); `+0x38b` = method 5
wait seconds (`0x6061e0`: accept time + wait < now); active entry `+0x07` = accept unix time.
`+0x182/+0x186` are task items (common = 0) given on accept; common given items are counted at
`+0x17e`. Container children are recursive (8815 -> 8837..8841 -> 15 leaves); `fillTaskFacts`
flattens them.

## A site that is the whole world (2026-12-22)

Step 1856 ("Mensagem do Sistema", under 1665) has method 4 and one site, (-9999, -9999, -9999) to (9999, 9999,
9999) — runtime, account 4. The character is always inside and the step stays open, so there is no place
to walk to: Auto Quest reports it as blocked, `no_site`.

What closes it (2026-12-23) [asm + runtime, account 4, steps 6460 and 1868]: the step has a talk (`+0x7a4`, window count
`+0x828`), so the periodic check `0x91fe00` opens it in `Win_NPC` (`0x91e180`) at most every 60 s (time of the last one at
`0x10a8558`), with the step id in game UI `+0x109c` and `4` in the dialog's `+0xfc`. Closing the window (`OnCommand(Win_NPC,
"IDCANCEL")`, `0x682270`) calls `0x927060`, which tells the server the site was reached; the step closes in about 1 s and the
next message opens. One window at a time: an older message (6460) hides the next one until it is closed.

## Where a target lives (2026-12-23) [data + runtime]

`MONSTER_ESSENCE +0x2cc` (elements.data; records of 0x680 bytes from 0x8af162): 0 land, 1 water, 2 air. Checked on
General de Ferro / Lobo Alucinado (0), Peixe Eclipse / Rainha Demoníaca Aquática (1) and Dragão de Jade 1745 (2). The last
flies 50-100 m up: 15 min of Auto Farm from the ground gave `unreachable` / `select_refused` and no kill.

`MONSTER_ESSENCE +0x230` physical defense, `+0x234..0x244` resistance to metal, wood, water, fire, earth [data; the order is
inferred from the monsters' own elements: fish have the third high, plants the first low]. A Sacerdote's Relampago, Tornado and
Flecha are taken as Metal: Esqueleto Pirata (1663) outlasted 18 s of them, 2026-12-23.

## A Task that a death starts (2026-12-23) [data + runtime, account 4]

990 (last of cultivation 4) has no giver. Template `+0xe6` is 1 on the ones that start by themselves (1867, 1766, 1581, 1594,
1596) and 0 on it; `+0xea` is 1 only on it, of the 8 compared. It stayed closed after 923 ended and was active, with step
991, right after the character died. `+0xea` = "started by a death" is inferred; `+0xe6` = "starts by itself" too.
