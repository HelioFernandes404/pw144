# Accelerated flight (Vôo Acelerado)

Static RE (asm of build 2457) and account 2 live, 2026-12-23. The user switched it on with the Client's button while its
memory was read; switching it off by our packet has not been seen yet.

## Live, 16:59:44 to 17:00:32

- [runtime] On: `host+0x6ed` 0 -> 1, `host+0x534` 7.5 -> 9.5, real speed 9.1 to 9.4 m/s, cooldown `host+0xbb4` 20000 counting down.
- [runtime] The charge ran down in real time, standing still too. At 0.4 s left the server switched it off (flag 0, 7.5 m/s); the
  flight went on.

## Switch: C2S 0x5a

- [asm] `CECSCCommand::Execute` 0x57bc10 (thiscall, vtable 0xdf2ae0 slot 2), command id 0x11, case
  0x57c066: refuses when `host+0x888 != 0`, when dead (state bit 7) or not flying (state bit 4), or when
  the opcode limiter has not run 500 ms; then sends 6 bytes through `send_game_data` 0x8c1040:
  `{u16 0x5a, i32 on}` with `on = !host[0x6ed]`. The button is a toggle, the packet is an explicit on/off.
  On: `5a 00 01 00 00 00`. Off: `5a 00 00 00 00 00`. It is the only sender of 0x5a found.
- [asm] Before the switch: `(host+0x778 & 0xf) == 0xf` (loaded), and cooldown 14 (`host+0xbb4`, getter
  0x57c860) must be 0 to switch ON; it is ignored when already on. Live 0/0 this session.
- [asm] Limiter: map at `[game+0x20]+0x110`, 0x5a = 500 ms (set at 0x835d2f). [runtime] node read: max 500.
- [asm] The Client checks neither the charge, nor the item, nor movement. The server decides.

## State

- [asm] `host+0x6ed` (u8): S2C 0xcf `{u8 on}` -> ECMSG 0x170 -> 0x4e89ea writes it. Cleared by S2C 0x60
  (takeoff, 0x4e8904) and the host init 0x527463. Landing (S2C 0x61, 0x4e895a) does NOT clear it:
  on = `state & 0x10` and `host[0x6ed]`.
- [asm] Speed: movement reads only `host+0x534`, never the flag. The server sends it (S2C -> 0x82d364 ->
  0x530470 case 1 copies 0x528..0x537). Climb, descent, cruise and the 3D line all use it.
- [runtime, snapshots 10 s apart, 2026-12-23 17:42:45-17:46:37 UTC, someone switched it on by hand]
  peak 9.49 m/s (normal 7.5) level and on a 3D descent. So 5 + 4.5: the bonus replaces the +2.5. It went
  on through 5 finished gathers and several hits. After the Client restart: 7.5 m/s and flag 0.

## Charge

- [asm] Equip slot 12 item (class 7): `+0xc0` ms, `+0xc4` s, `+0xc8` max s. Host tick 0x50574e subtracts the
  frame ms while flying and on, moving or not. S2C 0x62 `{u8 pack, u8 slot, u32 s}` (0x4e7596) and the item
  packet (0x56f150) overwrite both with the server's value.
- [runtime] Incident dumps: 300 s at 13:54, 48 s at 19:32 UTC = 252 s, about the length of the window above:
  hovering and gathering burn it too. It survives a restart of the Client.
- [asm] At 0 the Client only clamps the seconds; the flag goes off when the server says so.
  [inferred] The server sends S2C 0xcf 0 and the normal speed.

## Refill (later)

- [asm] 0x65c37f: element stone (class 5) dropped on the worn flyer (class 7): C2S 0x2b, 7 bytes
  `{u16 0x2b, u8 pack slot, u32 count}`; flyer in the bag (0x65c082): C2S 0x2c, 12 bytes
  `{u16 0x2c, u8, u8, u32 count, u32 flyer tid}` (which of the two slots comes first: not settled).

- [runtime, 2026-12-23 17:36, account 2] `flyfuel` with 1 Pedra Perfeita (5639, level 10): 0 -> 5,000 ms, 1 stone gone; with 2 more: 5,000 -> 15,000 ms.
  So 5 s a stone, 120 for the 600 s; the flyer's own numbers (`+0xd4` = 8) do not give it. The other stones are not measured: level 1-9
  (5630-5638), 15 for Pedra Imortal (11208) [elements.data].
- [runtime] `rush 1` and `rush 0` by the Payload both work: 7.5 -> 9.5 -> 7.5 m/s, the charge stands still at once after off, the 20 s of
  cooldown run on from the switch-on.

## Correction to flight.md

- [asm] Takeoff and landing are S2C 0x60 and 0x61, not 0x3c/0x3d: 0x8b1594 indexes byte table 0x8b4070 by the
  opcode itself (0x60 -> 0x8b29a9, 0x61 -> 0x8b29d0).
