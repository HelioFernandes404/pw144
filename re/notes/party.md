# Party (team)

Client build 2457, 2026-12-23.

## C2S, through `send_game_data` `0x8c1040`

| Packet | Layout | Source |
|---|---|---|
| Invite | `{u16 0x1b, u32 player id}` | asm `0x4e3010` |
| Accept | `{u16 0x1c, u32 inviter id, u32 sequence}` | asm `0x7cc0ee` (answer 6 = yes) |
| Refuse | `{u16 0x1d, u32 inviter id}` | asm `0x7cc13e` |
| Leave | `{u16 0x1e}` | asm `0x712e90` |
| Kick | `{u16 0x1f, u32 member id}` | asm `0x713090`; the meaning is inferred |

`0x4e3010` may divert the invite to a server addition (`convjogo`, `0x946500`) before it sends 0x1b [decomp]; the
Payload always sends 0x1b.

## The invite that arrives

- `0x4edb70` handles the message `{u32 inviter, u32 sequence, u16 pickup mode}` [asm]. When the inviter's name is not known
  yet it waits in `host + 0x1494` (12 bytes an entry, count `+0x1498`) and `0x50d4d0` goes on when the name comes [decomp].
- `0x7d4080` drops it when the player's options refuse invites (a byte of the settings at `[game+0x18] + 0x193`) or
  `0x4720e0(inviter)` says so (a black list, inferred) [decomp].
- Otherwise `0x7dc060(2, "Game_InviteGroup", text, 20000, inviter, sequence, 0)` adds a question to **list 2** of the
  array at `0x10b1e80` (16 bytes a list: data, end, capacity, count) [asm `0x7dc1b4`]. An entry has 0x1c bytes:
  name, text, timeout, tick, inviter, sequence, object [decomp `0x651fc0`].
- `0x6538e0` removes the entry when its 20 s are over [decomp].
- The question is only an icon until the player clicks on it, and the message box is created then [decomp `0x652070`,
  `0x652240`]. So the `command` verb has no dialog to confirm: the Payload sends 0x1c itself. The entry then stays until it
  expires [inferred].

## State

- `host + 0x7a8` = `CECTeam*`, 0 without a party [asm `0x4e6789`, `0x4e6898`].
- `CECTeam` (0x38 bytes, vtable `0xdef37c`): `+4` leader id, `+8` u16 pickup mode, `+0x14` members, `+0x18` count.
- `CECTeamMember` (0x68 bytes, vtable `0xdef374`): `+0xc` player id [asm `0x54a2a8`].
- Names: map `[game+0x1c] + 0x2c`, id -> name (`0x4c4860`) [asm].
- [runtime] Read on accounts 1 and 3 in one party: the same leader, the two members with both names. An invite waiting was
  not seen live yet.
