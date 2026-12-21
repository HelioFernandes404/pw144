# Player booths ("Loja Pessoal")

Account 2, 2026-12-21, at Cidade Sul (522, 628).

## Opening another player's booth [runtime]

The NPC hello opens it: `npchello <owner role id>` (C2S `{u16 0x23, u32 id}`,
re/notes/quests.md). The owner id is the market search entry's `+0x00` (re/notes/market-search.md).
Live: owner 555024 (shop "Matizin", seller "Jeferson") 2 m away -> the Client opened
"Loja Pessoal - Negociando Jeferson" (`CDlgBoothElse`) with its "Itens a Venda" and
"Itens Desejados".

## Where the Client keeps it [decomp + runtime]

`CECDealInventory` (vtable `0xdf03ac`), same `items +0x0c` / `size +0x10` as `CECInventory`, plus
`info +0x24`: 16 bytes per slot, `{i32 origin, i32 amount, u8 used, pad, i32 0}`.
`AddBoothItem` `0x55a0c0(item, origin, amount, price)` clones the item, sets `clone+0x14 = amount`
and `clone+0x1c = price` (unit price), and fills `info[slot]`.

| host offset | pack | source |
|---|---|---|
| `0xfec` | own booth, on sale | decomp `0x50d660` (hyp) |
| `0xff0` | own booth, wanted | decomp (hyp) |
| `0xff4` | open booth, on sale | runtime |
| `0xff8` | open booth, wanted (it buys) | runtime |

Live, Matizin: sale = 11314 x5 @25000, 808 x41 @7900, 803 x50 @7990; wanted = 808, 803, 818, 798,
each x100 @7075, the same as the market search (Comprando). `origin` numbers the booth's slots
across both lists (sale 0-2, wanted 3-6). Another booth opened before it showed 819/809 x300
@11188 and 799/804 @8788: the packs hold the last booth opened.

The open booth is dialog `Win_PShop2` [runtime]: while it is open the character does not move
(`moveto` is ignored); `OnCommand(Win_PShop2, IDCANCEL)` closes it and the character walks again.
Closing does not clear `0xff4`/`0xff8`, and a hello from too far opens nothing: the packs then
still hold the previous booth (live: a hello on Matizin 11 m away read C/V MAT3's lists). The
reader cannot tell which owner the packs belong to yet; stand next to the booth (2 m worked).

Live (2026-12-21) wanted lists read this way: MATS T4+ (268192) 798/818/808/803 x200 @7072;
CV>MAT (20145) 809 @11190, 819 @11501, 804/799 @8501, 798 @7072, 818/808/803 @7071, 802 @7003,
797 @2253 (x150); C/V MAT3 PG+ (360880) 797 x19 @2550, 802 @6990.

Selling to a booth (its wanted list) is not mapped yet.
