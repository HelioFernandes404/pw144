# PvP (PK) mode

- Buttons `Game_PVPOpen` / `Game_PVPClose` (handler 0x7ccc4a / 0x7ccca6) send C2S `0x52` / `0x53`, the opcode alone. Source: asm.
- 0x6a47f0 builds that menu: `host+0x658` (u8) set = PvP on; `host+0x65c` not 0 = no button to turn it off; `host+0x4c4` (level)
  below 0x1e = the greyed text, so level 30. Source: asm; `hypothesis` until read live.
- This server's own "bonuspvp" (strings at file 0xa4dc28): with PK on, +N% exp of every source (monsters, quests, gathering,
  crafting), added to Hiper EXP, and N times the ore of basic materials, up to a level the server sends (`percentual`,
  `nivel_maximo`, `mina`). Source: strings; the numbers are not known yet.
