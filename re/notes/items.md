# Items (elements.data and CECIvtrItem)

Source marks: [data] decoded from the shipped file, [live] account 4, 2026-12-22, read-only,
[decomp] Ghidra. In code: `core/game/items.cpp`, `core/features/wear.cpp`.

## Lists of data/elements.data

`{u32 count, count x record}`, one after the other; a record starts with its u32 id. Offsets of
the counts (MD5 `8caf00d0…`) [data: consecutive lists joined by their strides; names checked live]:

| List | count at | n | stride | name | shop price |
|---|---|---|---|---|---|
| weapons | 0x40540 | 2331 | 0x590 | +0xc | +0x2a8 [live] |
| armour | 0x36b220 | 2152 | 0x46c | +0xc | +0x1f0 [live] |
| accessories | 0x5be118 | 886 | 0x494 | +0xc | +0x24c [live] |
| potions | 0x6bc000 | 155 | 0x178 | +0xc | +0x168 [inferred: the field before the pile size] |
| materials | 0x6cc30c | 1014 | 0x170 | +0xc | +0x150 [live] |
| attack amulets | 0x727580 | 62 | 0x16c | +8 | +0x150 [live] |
| defence amulets | 0x72ce38 | 28 | 0x270 | +8 | ? |
| skill books | 0x73186a | 1297 | 0x15c | +8 | ? |
| scrolls, coins | 0x8123c2 | 27 | 0x160 | +4 | +0x150 [inferred] |
| arrows | 0x881ff2 | 58 | 0x37c | +8 | ? |
| quivers | 0x88eade | 27 | 0x154 | +8 | +0x148 [inferred] |
| stones | 0x89109e | 161 | 0x1dc | +8 | ? |
| pet eggs | 0x2b8abfc | 19 | 0x75c | +4 | ? |
| pet food | 0x2b937d4 | 16 | 0x168 | +4 | +0x158 [asm] |

- [live] means that the item's own `+0x20` holds that number. That an NPC asks exactly it: seen for
  the TK token only (16000); a server tax would add to it. [inferred] for the rest.
- Pet food [asm 0x572c2d..0x572c45]: the constructor copies record +0x15c to item +0x18 (pile), +0x154 to +0x1c (what a
  shop pays) and +0x158 to +0x20, the field that holds the shop price in the lists marked [live]. Água Fresca: 25, 50, 2000.
- To wear: weapons STR +0x250, AGI +0x254, INT +0x258, VIT +0x25c, class mask +0x260, level +0x264;
  armour: weapon-requirements.md; accessories: class mask +0x1e0, level +0x1e4 [data: value ranges].
- Slots: kinds of armour (count at 0x36ad54, 17 x 0x48) and of accessories (0x5bded4, 8 x 0x48):
  `{u32 id, wchar[32] name, u32 equip mask +0x44}`; an item names its kind at +8 [data; live for
  slots 1, 2, 4, 6, 7, 8].

## CECIvtrItem

- `+0x28` u32 equip mask (low half; high half at +0x2c): bit n = equipment slot n; 0 = not worn [decomp 0x500280; live].
- May wear, `0x5062e0(host, item)` [decomp]: level (or host +0x1678 if higher) >= item +0x58, STR
  +0x5c, AGI +0x60, VIT +0x68, INT +0x6c, reputation (host +0x648) >= +0x70, class mask +0x64 has bit
  host +0x6dc (class id).

## Putting it on

`host_use_item_in_pack` (0x500280, Payload verb `useitem`) on an item with an equip mask [decomp]:
checks 0x5062e0, takes the first free slot of the mask, else the first one, and sends C2S 0x11
`{u16 0x11, u8 bag slot, u8 equipment slot}` (0x8c90a0), which swaps the two. No new Payload verb is
needed. Not run live yet.

## NPC shops

- An NPC's sell service id is at `+0x2e4` of its NPC_ESSENCE record (count at 0x175aed2, 3591 x 0x370)
  [data: 675 NPCs name a service of the list].
- The sell service list: count at 0x1154816, 152 x 0x1128, `{u32 id, wchar[32] name, 8 pages}`; a page
  (+0x44 + 540 p) is `{wchar[8] title, 32 x 16 bytes starting with the u32 item tid}` [data: page
  titles and item names line up].
- The buy packet's index is `32 * page + slot`: the shop grid's click handler computes
  `(page << 5) + slot - 1` from the 1-based cell before 0x55a030 [asm 0x6dbcbe..0x6dbcca]. Live for the TK
  token (page 0, index 2) only; pages above 0 are not run live.
- `tcg npc buy` takes the cost from the item's shop price and reports the gold memory shows spent.

## Selling to an NPC (2026-12-23)

- `0x507880(host)` sells the "sell to NPC" pack (`host+0xfb0`): C2S 0x25, service type 2, data `{u32 n, n x {u32 tid (item+0xc),
  u32 main pack slot, u32 count, u32 price (item+0x1c)}}`; for the item class 0x37 the price is `item+0x1c * host+0x14dc`.
  Source: asm. It marks the main pack item (`+0x33 = 1`) until the server answers. Payload verb `npcsell`. Confirmed live 2026-12-23: 16 items of two characters left the pack at NPC 23964.
- NPCs that buy: NPC_ESSENCE `+0x2e8` not 0 (1108 = "Vender Itens", 395 NPCs). Source: data. NPC 11244 (Castelão, `+0x2dc` = 1)
  answered "Serviço não disponível" to `npcsell` (runtime): the same packet worked at a common merchant (23964). Quest gear has `item+0x1c` = 0: it sells for nothing;
  materials and potions carry their price. Source: runtime, 2026-12-23.

## HP and MP amulets (equipment slots 20 and 21)

- [runtime, accounts 1 and 3, 2026-12-25] The i32 at item + 0xc0 reads 569,420 and 441,730 on the Amuleto de Platina (27070), 1,636,859 and
  1,642,821 on the Hierograma de Platina (27071). [inferred] It is the points left to refill: the maxima in `elements.data` are 1,200,000 and 1,800,000,
  next to the shares it acts below (0.5 and 0.75) and the intervals (10,000 and 5,000 ms).
