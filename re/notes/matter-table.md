# Matter table: live Mines

`man = u32(world + 0x24)` (vtable `0xe22170`) is a hash table:
`buckets = u32(man + 0x1c)` (u32 array), `count = u32(man + 0x28)` (1..4096).
Each bucket is a singly linked list of nodes `{ next +0, object +4, key +8 }`.

A node's object is a matter when `u32(obj + 0xb4) == 8` (NPC is 6). A gatherable Mine has
`u32(obj + 0x110) == key` (id), a `tid` at `+0x114` that appears in `core/game/data/mines.tsv`,
and `u8(obj + 0x150) == 2`. Position vec3f at `+0x3c`.

Mine ids change when the server respawns a Mine (and after relog); never hardcode them. The
Bridge passes `id - 2^32` (signed) to `PlayerAPI.GetObjectPos`/`Pickup`.

Guard the walk: stop after 8192 nodes or on a revisited node (the table can change mid-read).

Mine categories come from the tid group in `mines.tsv` (game classification):
2861 wood, 2862 metal, 2863 stone, 2864 energy, 2865 herb.
