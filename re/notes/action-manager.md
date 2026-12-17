# Host action manager

`am = u32(host + 0x13f8)` (vtable `0xdeb1b0`). Active group `g = u32(am + 0x38)` (0..2).
Group vector `u32(am + 0x08 + 16*g)`, count `u32(am + 0x14 + 16*g)` (1..64 when valid).
Each entry points to an action: id at `+0x04` (0 idle, 2 move, 0xb gather).
For gather actions, `u8(+0x28) == 1` while casting and `u32(+0x2c)` is the Mine tid.

`PlayerAPI.HaveAction()` reads this structure. It can stay true after a gathering finished
(an idle action lingers), so "action ended" is not a success signal; "Mine vanished while the
host stood within ~6 m after a gather action" is.
