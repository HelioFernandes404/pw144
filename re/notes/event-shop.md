# Event shop (Gold Evento)

Two shops share one code: `CECQShop` (vtable 0xdf3b0c, `data/gshop.data`, paid with bought gold) and
`CECBackShop` (vtable 0xdf3b44, `data/gshop1.data`, paid with Gold Evento). Read 2026-12-25.

- **Balance** (asm): virtual +0x1c returns host `+0x14d8` (`cash`, 0x58d400) or `+0x14e4` (`event_gold`, 0x58d6e0).
  Hundredths: the window divides by 100. Runtime: 1800 on heliowb, 2000 on heliowbgod.
- **Buy** (decomp 0x58d700, virtual +0x20 of `CECBackShop`): C2S 0x7a
  `{u16 0x7a, u32 1, u32 tid, u32 record, u32 price slot}`. An item with `+0x564` set goes by NPC service 0x5e instead.
- **`gshop1.data`** (file decode): `{u32 timestamp, u32 count, count x 1412 bytes}`; in a record: u32 number (its place,
  from 0), +0x8c tid, +0x90 count, +0x94 price of slot 0.
- Amuleto de Ouro 26645 (600,000 of charge): record 579, slot 0, 800 = 8.00 Gold Evento.
