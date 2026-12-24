# Other players (build 2457)

Found through the player branch of `0x510900`, the select-target check for ids >= 0:
- `world+0x1c` is the CECPlayerMan (vtable `0xe22680`).
- `[pm+8]+0x28` is the host.
- Ids are looked up in the hash map at `pm+0x14`, under the critical section at `pm+0x120`.

That map has the same layout as the NPC manager: buckets at `pm+0x20`, count at `pm+0x2c`, and
nodes `{next, object, key}`.

Objects are CECElsePlayer (vtable `0xde9c70`):
- kind `+0xb4` is 3;
- position is `+0x3c`, as for every world object;
- id `+0x4b8` equals the node key.

The host is not in this map.

Live (2026-12-17): one other player, 114 m away, id 0x70fb0.

Auto Farm uses the list in two ways:
- it does not choose mobs within `playerAvoidM` of another player;
- it reports a crowded Hunting Ground when a player stays inside it.

## What another player is doing (decomp and asm; the pick-up work also seen live)

- `else_player+0x9fc` is its work manager (CECEPWorkMan). `0x4d7530` queues works on it; the list of
  priority 1 is read as an array at `+0x14` with its count at `+0x20` (inferred).
- Works (names from RTTI): vtable `0xde9dfc` CECEPWorkIdle (type 7 at `+4`), `0xde9dcc` CECEPWorkPickUp (type 4).
- `0x4d7d70` handles S2C `0x7e` (gather began: Mine id, seconds) and `0x7f` (it ended): the first queues a
  CECEPWorkPickUp with mode 1 at `+0x18` and the Mine's tid at `+0x1c`, the second removes type 4.
- `+0x7e0` (Mine id) and `+0x7e4` (position) are filled only for Mines with a byte at `+0x180` set. Live
  (2026-12-23): 0 in a player who took two Mines of account 2, so they do not tell a common gather.

Live (2026-12-23): in both cases with players recorded, the Mine that vanished had the same player standing
2.7 m from it. The Route uses the position only (`core/features/rivals.h`). Recorder:
`runs/account-2/tools/player-sampler.py`.

Live (2026-12-23, 14:55:45 to 14:55:53 and once more with tid 3082): the work list of a player 1 m from a Mine of tid 3092 held type 4, mode 1,
tid 3092 while it gathered. So the list at `+0x14`/`+0x20` and the fields `+0x18`, `+0x1c` read right; not used by code yet.

## Who has us as target (runtime, death dump of 2026-12-23 16:58:35)

`else_player+0x59c` holds the id of the player's selected target, at the same offset as in the host. In the dump the player beside the
dead character had its id there; none of the 5 monsters within 60 m had it (`npc+0x1fc`). About 5,000 HP were lost in 11 s, `flyto`
answered "cannot move now" meanwhile. A selection alone is no attack: `Hostiles` also wants HP lost with no monster after us.

Second death by a player, 2026-12-23 19:13:43: 183840, whose hit at 19:06 had marked them, found the character again 1,300 m away. Dump: 21.9 m off, `+0x59c`
already 0, our id at `else_player+0x7c8` (meaning unknown). In its last 8 s the character rose 4 m with a flight ordered, as if held: a stun [inferred].

## Safe zones (`maps/<map>/region.clt`) [data]

UTF-16 text; `[region]`: name in quotes, `type points`, then `x y z` per point. The world map has 69: 67 of type 1, most named 安全区 (safe zone),
the rest 0. That a player cannot attack inside is inferred from the name; not seen live.
