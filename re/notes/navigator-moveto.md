# Navigator: MoveTo(x, z, y) patch

Lua `PlayerAPI.MoveTo(x, z)` in build 2457 only walks short distances. The patch at `0x84e3ba`
(0x7b bytes, `core/inject/patches/navigator.s`) replaces the body after the X/Z float conversion:

- 3 arguments: builds a Vec3 (x, y from the 3rd arg, z) on the stack and calls the native auto
  move `0x81aa10` (`ecx` = &vec, push 0). This is the same path as the map "auto move" command:
  long-distance pathing, no NPC/quest target.
- 2 arguments: keeps the original message (id `0x14a`) sent through `0x8253d0`.

Reusable: `0x81aa10` is the generic long-distance pathing entry point; the Payload can call it
directly with any destination.
