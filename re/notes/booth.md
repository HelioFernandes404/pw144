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
It also stops `useitem`: a mace bought there was not worn until the window was closed (runtime, 2026-12-25).
Closing does not clear `0xff4`/`0xff8`, and a hello from too far opens nothing: the packs then
still hold the previous booth (live: a hello on Matizin 11 m away read C/V MAT3's lists). The
reader cannot tell which owner the packs belong to yet; stand next to the booth (2 m worked).

Live (2026-12-21) wanted lists read this way: MATS T4+ (268192) 798/818/808/803 x200 @7072;
CV>MAT (20145) 809 @11190, 819 @11501, 804/799 @8501, 798 @7072, 818/808/803 @7071, 802 @7003,
797 @2253 (x150); C/V MAT3 PG+ (360880) 797 x19 @2550, 802 @6990.

## Selling to a booth [decomp + runtime]

The UI path: dragging a pack item onto the booth's wanted entry (`0x5b88e0`) adds a clone to
`host+0xfb0` with `AddBoothItem(item, origin = the wanted entry's slot, amount, price)` and sets
`info[i]+0xc = our pack slot`; "Vender" asks `Game_PSellOut` and on OK `0x507ef0` sends, from
`0xfb0`:

    C2S 0x25 NPC service 0x15, len 16 + 12n:
    {u32 booth crc (host+0xf78), u32 0, u32 (left unwritten by the Client), u32 n,
     n x {u32 tid, u16 booth slot, u16 pack slot, u32 count}}

`host+0xf78` is the second field of the S2C booth items message `{owner, crc, n, items}`
(`0x4f59c0`, which also clears `0xff4`/`0xff8` for another player's booth).
`0x507c00` (service 0x13, from `host+0xfac`) is the buy from a booth [asm]: the same layout, the third u32
is how many money bills to use (0 = gold only), and an entry's second u16 is 0. `boothbuy <crc> <tid> <booth slot> <count>` sends
it (`tcg booth-buy --owner ID --item TID --max PRICE`). Live 2026-12-23: item 8312, count 1, 300,000 gold, bought first try [runtime]. The Client asks for
`price x count <= money (host+0x5a0) + bills x 10,000,000` and for free pack slots; the price itself is not sent.

Live (2026-12-21): a manual sale filled `0xfb0` with exactly these fields (808: slot 3, 34 units,
pack slot 12, crc 0x6b29ab5f) and paid 121 x 7075; the Payload's own `boothsell` then sold 797
x1 to C/V MAT3 (+2550, twice), 797 x2, and 802 x9 + 797 x11 to CV>MAT (+87810 = expected).
The first Payload sale, right after a login, got "Servico nao disponivel" and no effect; the
cause is unknown, so `tcg booth-sell` checks the money and retries once.

Buying, live (2026-12-23, account 2): `boothbuy` of 10 x 5639 at 970 was sent three times 45 to 55 s after a login with no effect (money
unchanged, no error in the Client's reply to us), then once 110 s after it: -9,700 and the 10 stones, a new pack slot. So the server refuses
booth deals for the first minute or two after a login [inferred from this and the refused sale above]; the packet was right all along.
