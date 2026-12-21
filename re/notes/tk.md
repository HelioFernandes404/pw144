# TK — Castigo e Louvor (build 2457 / The Classic)

Offline validation of the user's TK handoff against the shipped Client data (`data/tasks.data`,
`data/elements.data`, `configs.pck`). Tags: **[data]** = decoded from the files / decompiled
template loader (deterministic), **[static]** = decompiled Client code, **[hyp]** = still needs a
live check. The client `tasks.data` in "The Classic PW 1.4.4" was modified by the server
(timestamp 2025-11-23); values below are from that file, not pwdatabase.

## Task tree (all 9 tiers share the same shape)

`tasks.data` header: `{u32 0x93858361, u32 0x7c, u32 count 11063}` then `count` record offsets;
each record contains the fixed 0x436-byte block, its variable-length arrays, 4 strings, five
`0x574`-style script tables, then `u32 child_count` and the children recursively. The fixed block
is loaded into `ATaskTempl + 4` (template offset = record offset + 4).

Root tasks: **8798** (60–64), **8814** (65–69), **8815** (70–74), **8816** (75–79),
**8817** (80–84), **8818** (85–89), **8819** (90–94), **8820**/**8821** (95–105, Imortal /
Demônio), all named `^ffffffCastigo e Louvor`, giver **14335** for 60–79 and **14347** for 80–94,
**14336**/**14337** for 95+. Level band is template `+0x14e/+0x152` (file offsets 0x14a/0x14e).

### 8815 (level 70–74) [data]

- type `+0x49` = 7, method `+0x343` = 0 (container), timer field `+0x4d` = 0, solo
  (`+0x2c1` = 0).
- giver NPC **14335** (Enviado do Castigo); deliver NPC 0 (container closes by itself).
- **Required to accept**: template `+0x170` / `+0x174` (0x11-byte ITEM array) = **14311 x1**
  (`Sinal de Prêmio e Castigo 3`, common = 1). `0x9225b0` checks these items and returns code 9
  when one is missing. (The array is not "given"; see below.)
- **Given on accept**: template `+0x182` / `+0x186` = **14326 x1** (`Caixa de Brocado`,
  common = 0 → task pack). Common given items are counted at `+0x17e`; task items at `+0x182`.
- **Reward** (`AWARD_DATA` at template `+0x408`): exp **81000**, gold 0, `+0x11` = **16200**
  (SP / alma), one candidate with common item **42871 x2** (`Prêmio Token`). The 3x server rate is
  already baked into the client data: 27000 × 3 = 81000 and 5400 × 3 = 16200. [data]
- **Children**: 5 containers **8837..8841** (`Por Justiça`), all `+0x9a = 0`, `+0x9b = 0`:
  `0x923c70` starts every sibling when `+0x9b == 0`. Each container has `+0x9c = 1` (fails if a
  child fails) and `+0x9d = 1`: a completed child container completes the parent immediately
  (`0x924650`). So all five variants go active, and **any one** complete chain (box + 70 kills +
  wait) finishes 8815.
- Each container 8837..8841 has three children, all started together:
  1. `Louve os Bons` **8948..8952**: method 2, deliver NPC **9426** (`Líder da Vila Perdida`),
     wants **14326 x1** (the Caixa de Brocado given by 8815).
  2. `Castigue o Mal` **8842..8846**: method 1, kill **70** of one monster.
  3. `Siga o Conselho` **8847..8851**: method 5, deliver NPC **14335**, wait **1200** seconds
     (template `+0x38b`). Text says "60 minutos", but the shipped task field is 1200 s = 20 min;
     `0x6061e0` can-finish: `accept_time (+0x07) + wait_seconds (+0x38b) < now`, or
     `wait_seconds == 0`. [data, static] Confirm the live timer when testing.

| Variant | Container | Kill task | Monster tid | Name | Lv | HP | Base exp | Spawn text coord | Spawn points (world) |
|---|---|---|---|---|---|---|---|---|---|
| 1 | 8837 | 8842 | 7008 | Chefe sem Cabeça | 70 | 19726 | 352 | 598,461 | near (1759..1834, -699..-639) |
| 2 | 8838 | 8843 | 7059 | Rato Infernal Ressuscitado | 71 | 20238 | 358 | 647,475 | near (2577..2695, -783..-744) |
| 3 | 8839 | 8844 | 7048 | Espectro de Orquídea | 72 | 20757 | 362 | 642,498 | near (2060..2189, 213..371) |
| 4 | 8840 | 8845 | 7043 | Lobo Infernal Ressuscitado | 73 | 26187 | 366 | 660,460 | near (2695..2750, -1259..-1071) |
| 5 | 8841 | 8846 | 7054 | Serpente Infernal | 73 | 21426 | 368 | 666,408 | near (2699..2795, -1486..-1357) |

`configs\coord_data.txt` rows for all five monsters exist in `world` (10–32 points each). The
text coordinates are the game map cell; world = `((cell_x - 400) * 10, (cell_z - 550) * 10)`.

## NPCs and token shop [data]

`coord_data.txt` uses the same map-cell transform: map cell `(x/10 + 400, z/10 + 550)`.
NPC 14335 has 11 world spawns; the four in the handoff are (531,644), (638,565), (473,331) and
(663,365) ≈ world (1305.99, 942.78), (2378.87, 151.62), (734.0, -2194.39), (2632.38, -1854.2).
NPC **9426** is at world **(2382.25, 220.07, -742.28)** (one spawn, map cell 638,476).

`elements.data`:
- `NPC_ESSENCE` count 3591 at 0x175aed2, stride 0x370. NPC 14335 record at 0x18810c6:
  `+0x2e4` = **14344** (NPC sell service), `+0x2f8`/`+0x2fc` = 14338/14341 (task services),
  no transmit service.
- `NPC_SELL_SERVICE` record 14344 at **0x11bb71a**: `{u32 id, wchar name[32] "Sinal de Prêmio e
  Castigo", ... item slots at +0x60, stride 0x10}` with **14309..14317** (tokens 1..9) at
  0-based indices 0..8. So token 14311 is index **2**.
- `ITEM_ESSENCE` records stride **0x158**: `id` +0, `wchar name` +4, price at **+0x144/+0x148**.
  Tokens 14309..14317 cost 12000, 14000, **16000**, 18000, 20000, 22000, 24000, 26000, 26000.
  Caixa de Brocado 14326 price 0. Prêmio Token 42871 price 21223.
- Item 14311 also appears in the 14344 list; handoff's "16000 moedas" matches +0x144.

## NPC shop purchase protocol [static]

Decompiled from `0x507560` (buy), `0x507880` (sell), `0x55a0c0` / `0x55a030` (cart add),
`0x6db950` (shop grid click), `0x6d96c0` (buy commit), `0x686910` (NPC service 0x80000001/2 opens
`Win_Shop` + `Win_Inventory`; 0x506d60 prepares the shop):
- The buy cart is host `+0xfac` (`CECDealInventory`: items at +0x0c, size +0x10, metadata
  0x10 bytes/slot at +0x24). Each metadata slot is `{u32 shop_index, u32 count, u8 locked, u32 ?}`;
  item price is `CECIvtrItem + 0x1c`.
- `0x507560(host)` builds **C2S 0x25 service type 1** and checks free main-pack slots and money
  (`host + 0x5a0`). Exact bytes:
  `u16 0x25 | u32 1 | u32 len = 28 + 12*N | u32 0 x6 | u32 N | N x {u32 tid, u32 shop_index, u32 count}`.
  It sends via `send_game_data` and clears the cart. There is **no** open-shop packet: the NPC
  hello (`0x25`->`0x23` hello / C2S 0x23) opens the service session; shop contents come from the
  local elements.data service record.
- Sell (`0x507880`) is **type 2**: `u16 0x25 | u32 2 | u32 len = 4 + 16*N | u32 N | N x
  {u32 tid, u32 pack_slot, u32 count, u32 price}` (entries from host `+0xfb0`).
- Repair/repair-all use type 0x13/0x15 from the same deal inventories; not needed for TK.
- `second` metadata in a buy entry has `shop_index` 0-based; for 14311 in service 14344 it is 2.
  `Payload` verb `npcbuy <tid> <index> <count>` sends this packet (`payload/src/game.cpp`).
  [hyp] live: whether the server needs only npcHello, and whether its index is 0- or 1-based;
  the first live run must check it (if refused, try 3, then inspect the server reply/UI).

## Implementation in this repo

- `game::TaskInfo::needed` (template +0x170/+0x174), `TaskInfo::waitSeconds` and
  `SubTask::waitSeconds` (+0x38b), recursive flattening of container children (depth ≤ 4, 64
  steps max) so 8815 exposes 8837..8841 and the 15 leaves to the planner.
- `game::ActiveQuest::acceptTime` (+0x07) and `waitSeconds`; `QuestEngine::complete` handles
  method 5 with wall-clock seconds (`accept + wait <= now`).
- `QuestEngine` accepts a task whose `needed` item is missing if `QuestConfig::shopOffers` has an
  offer: it walks to the offer NPC, sends npcHello, calls `exec_.npcBuy(tid, index, count)`, waits
  for the item to appear in the pack (`quest.bought` event), then accepts. `QuestEngine` only
  considers tasks whose needed items are either owned or buyable (`missing_item` rejection).
- Daemon does **not** register the TK 70–74 offer yet (live check 1 pending). Value to enable:
  `shopOffers[14311] = {npc 14335, index 2, 16000}`.
- `payload` verb `npcbuy` builds the exact type-1 packet; tests in `test_quests.cpp` and
  `test_questing.cpp` cover needed/wait fields, method 5 completion, nested TK container and the
  buy→accept flow.

## Still to validate live (MVP 70–74)

1. Buy packet: npcHello at 14335 → `npcbuy 14311 2 1` → token 14311 in main pack, money -16000.
   If refused, check index base (1 vs 0) and whether a shop-open service command is required.
2. Accept 8815 consumes 14311 and gives 14326 in the task pack; five containers 8837..8841 go
   active; box delivery to 9426 completes one `Louve os Bons`; matching kill task (7008 etc)
   plus wait task (1200 s) completes one container and 8815, awards 81000 exp / 16200 SP /
   42871 x2.
3. Real timer: 1200 s vs the 60 min text; server may override.
4. Check task-pack items are visible in the task UI and that the four unused containers do not fail
   8815 (+0x9c) after one container succeeds.
5. Level-up crossing 74 → 75: the next tier root is 8816 and token 14312 (index 3); add its
   shop offer once the above works. Other tokens/indices are in this note; NPCs are 14347
   (80–94) and 14336/14337 (95+).
