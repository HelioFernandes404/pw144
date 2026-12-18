# Weapon requirements (elements.data, WEAPON_ESSENCE)

Offline decode of `data/elements.data` (MD5 `8caf00d0…`). Records of the dagger list
(`id_major_type 23749`, `id_sub_type 25719`) are 0x590 (1424) bytes apart.

| Off | Field | Status |
|---|---|---|
| 0x000 | u32 id | verified |
| 0x004 / 0x008 | u32 id_major_type / id_sub_type | verified |
| 0x00c | wchar[32] name | verified |
| 0x04c.. | char[128] ×4 model/matter/icon paths | verified |
| 0x250 | i32 require_strength | verified (pattern) |
| 0x254 | i32 require_agility (DEX) | verified (pattern) |
| 0x260 | u32 class mask (32 = Mercenary) | verified (all daggers) |
| 0x264 | i32 require_level | verified |

Equipped weapon read live: equipment pack (`host+0xf9c`) slot 0, item `+0x0c` tid = 25767
"☆☆Picador de Gelo Cristalino", level 4, STR 5, DEX 9.

Mercenary daggers, STR / DEX by required level: 4: 5/9 · 5: 6/12, 7/15 · 7: 6/16 · 10: 7/22,
7/30 · 15: 10/38 · 19: 12/48 · 20: 14/62, 15/70 · 22: 15/68 · 25: 17/77, 19/92 · 30: 19/92 ·
… · 100: 54/302.

## In code (phase 0.4 step 7)

`core/game/weapons.{h,cpp}`: `parseDaggers` scans elements.data for the major/sub dagger type pair (offset-independent) and `strengthTarget` takes the highest STR of the class mask up to a level. Test `real elements.data` checks the table above on the shipped file: level 4 → 5, 9 → 7, 15 → 10, 20 → 15.
Auto Leveling spends unspent points with C2S 0x16, Full DEX: STR up to the target, the rest DEX.
