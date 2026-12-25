# Quests II: award items, chains, collect items, teleport items (build 2457)

Follow-up to [quests.md](quests.md). Tags: [static] decompile/disassembly (checked with
`scripts/re re/ghidra/decomp.py` on tools/re-proj), [live] account 3 via `tcg peek` (2026-12-19),
[hyp] not proven. Drafted with pi + pi-ghidra (DeepSeek v4.1 flash), every claim re-checked.

## 1. AWARD_DATA reward items (0x10d bytes, loader 0x928bd0)

```
award + 0x00 u32 gold            award + 0x04 u32 exp
award + 0x0d u32 next task id    (section 2)
award + 0x11 u32 [hyp: SP]       20127: 3900 (exp 12000)
award + 0x3d u32 world id        teleport on award (section 4)
award + 0x41 f32 x, +0x45 y, +0x49 z
award + 0x59 u32 cand_count      number of reward choices
award + 0x5d AWARD_CAND* cands   array of cand_count x 0x11
```

AWARD_CAND (0x11, packed) [static 0x928bd0, 0x921760; live]:

| Off | Field |
|---|---|
| +0x00 | u32 item count |
| +0x04 | u32 count of common items (item +4 != 0), computed on load |
| +0x08 | u32 count of task items (item +4 == 0), computed on load |
| +0x0c | ITEM* items (count x 0x11) |
| +0x10 | u8 random: 1 = server rolls one item by probability [hyp from data: set on 20102 / 20191 whose probabilities sum to ~1] |

File order per cand: u8 random, u32 count, then count x 0x11 items.

ITEM (0x11, packed; same struct as the given (+0x186) and wanted (+0x35f) item lists) [static; live]:
`{u32 tid, u8 common, u32 count, f32 probability, i32 period}` (period: [hyp] expiry, 0 everywhere seen).

Live examples:
- 20127 "Vingança do Oficial": 2 cands, `{25786 x1}` / `{25788 x1}`, both common, p 1.0.
- 20101: 2 cands `{25769}` / `{25776}`; 20079: 1 cand `{24947 task item x1}`.
- 20102: 1 cand, random=1, 5 items with p 0.3/0.3/0.4/1.0/1.0. 20191 "Baú Perfeito": random=1, 25 items.

Choice flow [static]:
- 0x686910 (NPC dialog, service 0x80000007) builds the award via 0x927010 → 0x922de0 → 0x921760
  (deep copy). `cand_count < 2` → 0x5aad10(task, 0) sends return with choice 0. Else 0x5ab180
  opens the award dialog: one `Rdo_Award%d` row per cand, `Item_%02d%02d` / `Img_%02d%02d` per item.
- 0x5aae60 (confirm) sends the 0-based index of the checked `Rdo_AwardN` (N-1) through 0x5aad10
  (or task notify type 0x12 via vtable +0x194, or 0x91fba0, by dialog mode).
- For Auto Quest: choice = index into `cands`; read cands[i].items to pick (e.g. by class/tid).

Also from 0x922de0 / 0x927010 [static; live]: active entry `+0x06 & 2` picks the success award
(template +0x400 type, +0x408) over the failure award (+0x404, +0x40c); active entry **+0x07** is the
u32 accept time (unix; live 1797650268, now 1797655224), passed with now (0x91e580) for award type 2.
quests.md has "+0x08 [hyp: accept time]": it is +0x07.

- **Finish without an NPC** [decomp 0x5aae60, 0x91e620]: when the dialog was not opened by an NPC and `0x91ef20` says the
  task is finished, the choice goes as task notify `{u16 0x31, u32 4, u8 0x12, u16 task, u8 choice}`; `0x91fba0` sends
  type 0x15 instead, for the other kind of dialog. Payload verb `taskfinish <task> <choice>`.
- 63601 "Voo Iniciante" is a task dice [data: 100% task 50416, method 5, no NPC, level 30]; used on account 3 it started
  50416 [runtime, 2026-12-24]. Its rewards are five flyers, class mask at record +0x274 [data]: 63666 = 3, 63668 = 24
  (classes 3 and 4: "Espírito Celeste"), 63669 = 192, 63670 = 36, 63667 = 768; all level 30 (+0x250).

## 2. Chains and sub-tasks

- **award +0x0d = next task** [static 0x923fa0: `if (award[0xd]) lookup in [game+0x228]`; live 20482
  → 20483, 20485 → 20486]. 0x923fa0 (pre-deliver check) folds the next task's template fields into
  its checks; the server starts the next task itself (20486 became active on delivery).
- Tree pointers [static 0x92b130 loader; +0x554 set there]: +0x550 parent, +0x554 prev sibling, +0x558 next sibling,
  +0x55c first child.
- Child selection on accept, 0x923c70 [static]:
  - parent **+0x9a == 0**: walk children from +0x55c; with parent **+0x9b == 0** all children start
    together, with +0x9b != 0 only the first one (sequential).
  - +0x9a != 0: only one child, the Nth, N from a byte array in the accept data ([hyp] server-chosen).
- After a child finishes, 0x924650 [static]:
  - entry `+6 & 2` clear (failed) and child **+0x9c** set → parent fails too.
  - entry `+6 & 2` set (succeeded) and child **+0x9d** set → parent succeeds too (0x921700(.., 1)).
  - otherwise, parent +0x9b set and the child has a next sibling (+0x558) not yet active → that
    sibling is started (0x923c70) = sequential steps; no sibling → parent closes.
  - A parent that closes: with **+0x347** (finish type) != 0 it stays in the list, marked finished
    (entry `+6 |= 1`), until its own return; with 0 its award is given and the walk goes on to its
    own parent [static 0x924650]. "No sibling" also needs no other child still in the list
    (parent entry `+5` first child == 0xff).
  - So the return of a step is the final hand-in only when every container above it closes at once:
    `closesOnReturn` in `core/features/quest/active_tasks.cpp`.
  - Live 966 (account 4, 2026-12-22): `+0x9a..+0x9d` = 00 01 01 00, finish 0, steps 967 (method 2,
    finish 1, NPC 2873), 968 (kill, finish 0), 969 (talk, finish 1, NPC 2873, `+0x9d` = 1).
  - Bit 2 = success follows 0x922de0 (it picks the success award); names [hyp].
  - Parent +0x10f / +0x14b gate a follow-up call 0x91e150 [unknown].

### Finished list flags and retaking [decomp + live 2026-12-22]

- Entry `{u16 id, u8 flags, u8 count}`. `0x927150(list, id, success)` writes flags bit 0 = `!success`:
  the task failed or was abandoned. Live: 934 and 945 (abandoned, no exp) have it, 29 others do not.
- Premises `0x606a00`: only entries with bit 0 clear count; template `+0x1ed` = how many are needed
  (0 = all), else error 0xf.
- Taking it again `0x606500`: after a success only with template `+0x9f`, after a failure only with
  `+0xa0`, else error 6. Live 945: `+0x9f` = 0, `+0xa0` = 1.

## 3. Collect tasks (method 2)

- Can-finish 0x6061e0 → case 2 → 0x606120 [static]:
  - template **+0x363** u32 gold wanted (vs money, vtbl +0x5c = host +0x5a0).
  - **+0x367**, **+0x36b**: two more thresholds vs host +0x154c / +0x1550 (vtbl +8 = 0x91e480,
    +0xc = 0x91e490) [static; meaning unknown].
  - **+0x35b** count / **+0x35f** ITEM[] (stride **0x11**, not 0x1e): item +0 tid, +4 common,
    +5 count. common == 0 → task pack (vtbl +0x4c = 0x91e510, host +0xfa0); common != 0 → main
    pack (vtbl +0x50 = 0x91e530, host +0xf98). Inventory count must be >= count.
- **Stride fix** [static 0x929860 line `* 0x11`, 0x92a980; live]: 24755 "Colete Jiboias e
  Trovejantes" wants `{20582 x1}`, `{20595 x1}` at stride 0x11; 24835 `{31983}`, `{27422}`.
  `constants.task.item_size` was 0x1e (wrong after the first entry; 0x1e is only the monster
  entry): fixed to 0x11, test in test_quests.cpp.
- Item → monster: the client's only mapping is the kill-task entry itself (+0x357 monster tid +
  drop item). The trace UI 0x9266b0 shows only item / needed / held [pi, unverified]. The wiki
  (`wiki\wiki_monsterdrop.xml`, `CDlgWikiMonsterDrop`, `WikiSearchMonsterDropByItemID`) is a
  separate UI, not used by the task code [static, from pi; not opened]. Use MONSTER_ESSENCE drops.

## 4. Teleport items

Two mechanisms, both without an NPC.

**a. Transmit scroll = "Pedra de Teleporte" (any waypoint)** [static; live]
- elements.data list (stride 0x158, at 0x2bf0702): 14351, 26651, 33916 "Pedra de Teleporte",
  36905 特权传送石, 51130, 51252 "Pedra de Teleporte Perfeira" (14348 "Amuleto Comum" is in the
  same list, purpose unknown).
- Item class **0x27** = `CECIvtrTransmitScroll` (vtable 0xdf0d90, ctor 0x5732c0, DATA_TYPE 118 via
  the 0x5721c3 switch). Live: account 3 pack slot 6 = 33916 x135, class 39, vtable 0xdf0d90.
- Use: `host_use_item_in_pack` 0x500280 class 0x27 → opens `Win_WorldMapTravel`, 0x7388a0(0x76,
  slot). Picking a waypoint runs 0x7374a0 mode 0x76 → **0x5ed400** → C2S 14 bytes:
  `{u32 0x0100006d, u16 slot, u32 item tid, u32 waypoint id}` ([hyp] = u16 opcode 0x6d, u8 where 0,
  u8 count 1). The waypoint id is
  the dialog selection, checked against the waypoint table 0x10baa30 [asm 0x737a11..0x737a75: slot, item tid, then
  a pointer to the id and count 1]. `stone <pack slot> <item tid> <waypoint id>` sends it. Live 2026-12-23: 33916 in slot 12 to 3001, standing on the ground, arrived within 6 s, one stone taken, no gold [runtime].
  [hyp] Server takes one stone and may still require the waypoint activated; mode 0x76 skips the
  0x73bcb0 check of the NPC path.

**b. Task dice with a teleport award (fixed destinations)** [live]
- `CECIvtrTaskDice` (class 19, vtable 0xdf2438), elements.data list at 0x21e2e74 (2443 records,
  stride 0x1f8): `+0x144 {u32 task, f32 probability}[8]`. Class confirmed live (pack slot 2, tid
  63601, class 19, vtable 0xdf2438). [hyp, not observed] using one starts the task and its award
  +0x3d/+0x41 teleports.
- 12860..12865 "Pedra Telet. (Cid. das Espadas / Plumas / Feras / Dragão / Porto dos Sonhos /
  Universal)" → tasks 7018..7023, world 1, e.g. Feras (-1486.9, 253.0, 964.2).
- 25724 "Pergaminho de Teleporte" → task 20580 "Teletransporte" → (2670, 230, -1789) = 6301 Porto
  dos Sonhos. 16744 "Garça de Papel" → 7065 → (-103, 219, 4546). Others are instance/event
  (worlds 127, 132, 134, 137). 
- Town scroll list (`CECIvtrTownScroll` exists; mapping by name only [hyp]): 2100, 26652, 33917
  "Portal da Cidade", 36906.

## Open

- Send packet 0x6d once with a stone (needs approval; not done).
- award +0x11 (SP?), item +0x0d period, template +0x367/+0x36b, +0x9d, +0x10f/+0x14b.

## pi evaluation (2026-12-19)

- Setup: pi + pi-ghidra 12.2, model deepseek-v4.1-flash-fast. health 2 s; cold import+analysis of
  the original exe 9 min (46 056 functions; analysis capped at 600 s by pi-ghidra). t02..t05 ran
  in parallel, 319..486 s wall each, Ghidra calls serialized by the per-binary lock (queueing
  included). scripts/re on tools/re-proj: ~7 s per decompile.
- Correct and new to us: award cand/item layout, 0x5ab180 dialog, 0x923fa0 reads award +0x0d,
  +0x9a..+0x9d flags, item stride 0x11, wiki drop table, 0x27 → Win_WorldMapTravel → 0x5ed400.
- Wrong: t04 swaps the packs (0x91e510 reads +0xfa0 = task pack; 0x91e530 +0xf98 = main pack);
  t04 puts the monster count at +0xc (it is +4; +0xc is drop count); t05 calls 0x8c90a0/0x8c9150
  the "generic use item" (they are pack <-> equip slot packets 0x11/0x12, second byte indexes
  +0xf9c) and calls the last 0x6d field a "dialog/service id" (waypoint id); t02 says award type 3
  uses "level thresholds" (item-count thresholds); t01 "verbatim" paste of 0x928bd0 has
  `iVar10 + 10` where Ghidra gives `iVar10 + 5` (+0xa0 cleanup) [raw output not kept].

## Reward choice in code (2026-12-22)

- `+0x59` count and `+0x5d` list of choices (stride 0x11) are read for active Tasks
  (`ActiveQuest.choices`) [decomp: 0x686910 sends choice 0 when the count is below 2]. The position in
  the list is the choice the return packet carries [decomp]. The final return with choice 0 of a Task
  with no choice was accepted live (task 407, exp 3052 → 6052, 2026-12-22).
- A container that closes with its last step and has choices of its own: which index the server takes
  is not known, so it is left to the user (`choice_unknown`).
