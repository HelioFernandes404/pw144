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

Auto Leveling uses the list in two ways:
- it does not choose mobs within `playerAvoidM` of another player;
- it reports a crowded Hunting Ground when a player stays inside it.
