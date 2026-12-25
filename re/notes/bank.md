# Bank (storage) of the banker NPCs

Client build 2457, 2026-12-22.

- **Open** [asm]: `0x681b80(password)` sends C2S `{u16 0x25, u32 15, u32 4 + n, u32 n, n bytes of password}` to the
  greeted NPC; `n = 0` without a password. Service 14 (`0x6f8100`, `CDlgStorageChangePW`) changes the password:
  `{u16 old length, u16 new length, old, new}`.
- **Move** [asm]: `0x8c9390(where, bank slot, pack slot)` swaps a bank slot with a main pack slot: C2S
  `{u16 0x3a, u8 where, u8 bank slot, u8 pack slot}`. `where` = 3 + the number in the dialog's name
  (`Win_Storage` 3, `Win_Storage1` 4, `Win_Storage2` 5...) [decomp, `0x6f6e80`]. Moving part of a pile is `0x8c9510`.
- **Contents**: the packs after `host + 0xfa0` are all empty until the bank is opened [runtime, account 2]; which one
  is `where` 3 was not known then. It is the inventory at `host + 0xfd4` (16 slots) [runtime, accounts 1 and 3, 2026-12-24]:
  15 stacks swapped with `where` 3 showed up there one by one, each in the bank slot asked for.
- Payload verbs `bankopen`, `bankswap <where> <bank slot> <pack slot>`.

## Moving a pile inside the bag

- [asm] `0x8c8d90(from, to, count)` sends C2S `{u16 0x0d, u8 from, u8 to, u32 count}` for two slots of the main bag;
  `0x8c8e50(a, b)` beside it swaps them: `{u16 0x0c, u8 a, u8 b}`.
- Payload verb `bagmove <from> <to> <count>`. It joins two piles of one item and frees the slot [runtime, accounts 1 and
  3, 2026-12-25: Dublê de Corpo 7 + 2 and 8 + 2].
