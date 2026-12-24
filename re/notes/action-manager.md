# Host action manager

`am = u32(host + 0x13f8)` (vtable `0xdeb1b0`). Active group `g = u32(am + 0x38)` (0..2).
Group vector `u32(am + 0x08 + 16*g)`, count `u32(am + 0x14 + 16*g)` (1..64 when valid).
Each entry points to an action: id at `+0x04` (0 idle, 2 move, 0xb gather).
For gather actions, `u8(+0x28) == 1` while casting and `u32(+0x2c)` is the Mine tid.

`PlayerAPI.HaveAction()` reads this structure. It can stay true after a gathering finished
(an idle action lingers), so "action ended" is not a success signal; "Mine vanished while the
host stood within ~6 m after a gather action" is.

## Ending a gather

- [asm] `0x4e5550`: C2S `0x2a`, 2 bytes, no arguments (behind a cooldown entry of the Client, id 0x2a). 15 callers; `0x4f0840` finds the
  work of id 0xb and calls it when `u8(+0x28)` (the gather runs), so this is how the Client itself ends a gather.
- [runtime] `Win_AutoMove Stop` (Payload `stop`) ends a walk only. While the gather runs the Client moves nowhere: of the escapes on
  2026-12-23 whose reason is logged, 0 of 42 stalled in the climb with the gather already cancelled by a hit, 5 of 38 with it running or
  the monster only targeting us (an order from before may still have begun it).
- [inferred] Payload `cancelgather` (the same packet) frees the character: to be seen live.
- [runtime] 2026-12-23 19:29, after a restart: action Gathering stayed on, no order moved the character for 2 min; a new login freed it.
