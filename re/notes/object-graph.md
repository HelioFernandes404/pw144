# Object graph from the game global

```
game        = u32(0x010a7bcc)
engine      = u32(game + 0x04);   camera = u32(engine + 0xac)   (vtable 0xe89b04)
player_mgr  = u32(game + 0x1c)
world       = u32(player_mgr + 0x14)
host        = u32(player_mgr + 0x28)                            (vtable 0xdeaec0)
```

Host: position vec3f at `+0x3c` (metres; x/z on the ground plane, y height), action manager
pointer at `+0x13f8`. World: NPC manager `+0x20`, matter manager `+0x24`.

Re-read the chain every session; `world` and `host` change on relog/teleport. Validate the host
and manager vtables before trusting a pointer (a mismatch means "not in world").

Camera: eye `+0x14`, view `+0x68`, projection `+0xa8`, view x projection `+0xe8` (row-vector,
D3D style: clip = [x,y,z,1] * M). Not used since screen projection was dropped.
