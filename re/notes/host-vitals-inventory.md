# Host vitals (HP/MP), death state and inventory free slots (build 2457)

Static analysis only (Ghidra, `/tmp/re/proj`). Not yet checked live.
`host = u32(u32(u32(0x010a7bcc) + 0x1c) + 0x28)` (vtable `0xdeaec0`).

## 1. HP / MP [code]

| Field | Path | Type |
|---|---|---|
| current HP | `host + 0x4cc` | i32 |
| current MP | `host + 0x4d0` | i32 |
| max HP | `host + 0x518` | i32 |
| max MP | `host + 0x51c` | i32 |

(These are the usual `m_BasicProps.iCurHP/iCurMP` and `m_ExtProps.max_hp/max_mp`.)

Evidence: the help-script state object `CECScriptCheckStateInGame` (vtable `0xe23928`) has
one getter per slot, and each reads `game->+0x1c->+0x28` directly:
- slot `+0x24` = `0x8418a0` returns `[host+0x4cc]`; slot `+0x2c` = `0x8418c0` returns `[host+0x518]`.
- slot `+0x34` = `0x8418e0` returns `[host+0x4d0]`; slot `+0x3c` = `0x841900` returns `[host+0x51c]`.
- `CECScriptCheckPlayerHPPercentBetween::Check` (`0x83e380`) computes `slot24/slot2c` as a
  percentage, so `0x4cc` = current HP and `0x518` = max HP. `CheckPlayerMPPercentBetween`
  (`0x83e3d0`) does the same with `slot34/slot3c`.

PlayerAPI has no HP binding (its names are listed in the registrar `0x853a00`).

## 2. Death state [code]

`dead = (u32(host + 0x764) >> 7) & 1`, which is `GP_STATE_CORPSE` (0x80) in the host state word.

Evidence:
- `PlayerAPI.IsDead` binding `0x850a20` (registered at `0x853bed` with the name "IsDead")
  returns `([[wrapper+0x24]+4]+0x764 >> 7) & 1`.
- `CECScriptCheckStateInGame` slot `+0x5c` (`0x841d00`) returns the same bit. This is the
  `CheckPlayerIsDead` check.
- The "Pickup bit 7 of +0x764" in AGENTS.md is the same flag: Pickup refuses to run while the host is dead.
- Other bits of the same word, from the same state object: bit 5 (slot `+0x6c`, `0x841d40`) and
  bit 2 (slot `+0x74`, `0x841d60`). They are not identified yet [hyp]. One of them is probably sitting or fighting.
- `host + 0xb94`: `PlayerAPI.AcceptRevive` (`0x851150`) acts only when `[host+0xb94] == 0`.
  This is probably the "being revived/busy" field [hyp].

Revive:
- `PlayerAPI.ReviveInTown` (`0x8513e0`) calls `0x5cab40(0)`, which builds the C2S command
  type 4 (6 bytes: `u16 4, u32 param`) and sends it through `0x8c1040`. That makes it a
  cdecl native call with no `this`. The call is throttled by a cooldown counter (`0x4c8810(4)`).
- `PlayerAPI.AcceptRevive` calls `0x6d2d00` (C2S command type 5, param 0). It runs only if `[host+0xb94]==0`.
- Death dialog class `CDlgRevive` (vtable `0xe071b0`, factory `0x7eda60`). The UI loader binds the
  factory to `message4.xml` / `version01\message4.xml` (`0x7fabc0..0x7fabf2`). The dialog name is
  therefore almost certainly **`Win_Message4`** (the string exists in the exe) [hyp].
  Controls it touches (`0x6d2d80`): `Btn_Back` (revive in town), `Btn_Accept` (accept revive by
  other), `Btn_Decide`, `Txt_D`. The command names live in a runtime-built .data map and could
  not be read statically. Prefer the C2S calls above, or `PlayerAPI.ReviveInTown()`, over `OnCommand`.
- The server-side fix string "TC144 corr-reviver: revive without WORK_DEAD ..., closing the death
  dialog" shows the client also keeps a `CECHPWorkDead` work in the host work manager while dead.
  That is a secondary signal.

## 3. Inventory (pack) free slots [code]

```
pack  = u32(host + 0xf98)            # CECInventory*, vtable 0xdf0444
data  = u32(pack + 0x0c)             # CECIvtrItem*[]  (APtrArray data)
size  = i32(pack + 0x10)             # slot count = current capacity
free  = count(i in 0..size-1 where u32(data + 4*i) == 0)
item: tid = i32(item + 0x0c), count = i32(item + 0x14)
```

Evidence:
- The `CECInventory` object is 0x1c bytes: `+0` CECInventory vtable, `+4` APtrArray vtable,
  `+8` AArray vtable, `+0xc` data, `+0x10` size, `+0x14` max, `+0x18` grow (=0x10).
  Built in `CECHostPlayer::CreateInventories` (`0x4fe6c0`).
- `CreateInventories` initialises `[host+0xf98]` with size 0 (the server resizes it later),
  `[host+0xf9c]` with 0x26 slots (equipment), `[host+0xfa0]` with 0x20 (task pack, probably), and
  `+0xfa4/+0xfa8/+0xfac/+0xfb0/+0xfd4..` for other packs.
- `CECInventory::SetSize` (vtable+0x10, `0x55a990`) resizes the array and zeroes the new
  slots, so `size` is the capacity and empty slots are NULL. The vtable `+0x08/+0x0c` methods
  (`0x55a940`, `0x55b160`) loop `0..[+0x10]` over `[+0xc]` and skip NULLs.
- `CECScriptCheckStateInGame` slot `+0x1b4` (`0x8427b0`, "CheckInventoryItemCount") walks
  `[host+0xf98]` with exactly this layout and sums `item+0x14` when `item+0x0c == tid`.
- The "InventoryFull" message (`0x71e540`) is driven by a server error code (0x80). It does not
  read inventory memory.

## Proposed `re/symbols.toml` additions

```toml
[structs.host.fields]
cur_hp    = { offset = 0x4cc, type = "i32", status = "hypothesis", note = "script state getter 0x8418a0" }
cur_mp    = { offset = 0x4d0, type = "i32", status = "hypothesis", note = "0x8418e0" }
max_hp    = { offset = 0x518, type = "i32", status = "hypothesis", note = "0x8418c0; HP% = cur/max in 0x83e380" }
max_mp    = { offset = 0x51c, type = "i32", status = "hypothesis", note = "0x841900" }
state     = { offset = 0x764, type = "u32", status = "hypothesis", note = "bit7 = dead (PlayerAPI.IsDead 0x850a20); replaces gather_flags" }
revive_busy = { offset = 0xb94, type = "u32", status = "hypothesis", note = "AcceptRevive needs 0" }
pack      = { offset = 0xf98, type = "ptr", status = "hypothesis", note = "CECInventory* main pack" }
equip     = { offset = 0xf9c, type = "ptr", status = "hypothesis", note = "CECInventory*, 0x26 slots" }
task_pack = { offset = 0xfa0, type = "ptr", status = "hypothesis", note = "CECInventory*, 0x20 slots" }

[structs.inventory]
vtable = 0xdf0444
status = "hypothesis"
note   = "re/notes/host-vitals-inventory.md"
[structs.inventory.fields]
items = { offset = 0x0c, type = "ptr", status = "hypothesis", note = "CECIvtrItem*[size], NULL = empty" }
size  = { offset = 0x10, type = "i32", status = "hypothesis", note = "capacity" }

[structs.inventory_item]
status = "hypothesis"
[structs.inventory_item.fields]
tid   = { offset = 0x0c, type = "i32", status = "hypothesis" }
count = { offset = 0x14, type = "i32", status = "hypothesis" }

[constants.host_state_bit]
status = "hypothesis"
dead   = 0x80

[functions.send_revive_in_town]
address   = 0x5cab40
signature = "void __cdecl SendReviveInTown(int param /*0*/)"   # C2S cmd 4, throttled
status    = "hypothesis"

[functions.send_accept_revive]
address   = 0x6d2d00
signature = "void __cdecl SendAcceptRevive(void)"              # C2S cmd 5
status    = "hypothesis"

[ui.revive_dialog]
name    = "Win_Message4"     # CDlgRevive, message4.xml; Btn_Back / Btn_Accept
vtable  = 0xe071b0
status  = "hypothesis"
```

## Live check

1. HP/MP: `i32(host+0x4cc)/i32(host+0x518)` should equal the HP "cur/max" in the head bar
   (`Win_Hpmpxp`). Take damage or sit and watch the current value move. The max value changes
   on level-up or when you equip items. MP at `+0x4d0/+0x51c` should match the blue bar.
2. Dead flag: bit 7 of `u32(host+0x764)` is 0 while alive. It should flip to 1 on death, while
   the revive dialog (`Win_Message4`, check with `DlgApi.IsDialogShow`) is shown, and go back to
   0 after revive. Expect cur HP = 0 at the same time.
3. Pack: `u32(pack) == 0xdf0444`. `size` should equal the number of bag slots shown (for
   example 32/48/64), and `size - free` should equal the occupied icons in `Win_Inventory`.
   After a gather of a new material, `free` should drop by 1. Stacking onto an existing stack
   leaves it unchanged, and the matching item's `+0x14` count goes up instead.
4. Equip (`+0xf9c`) should report size 0x26, which confirms the inventory struct layout.

## Correction (phase 0.4)

`0x5cab40` starts `push ecx; push esi; ...; add ecx, 0x110`: it is a **thiscall** (ecx = a
network/session object), not `cdecl(int 0)`. The Payload's `revive` verb called it without
`ecx`, so the Daemon no longer uses it (`PayloadExecutor::reviveInTown` returns false) until the
revive path is mapped again (phase 0.4 step 8).
`0x851150` is PlayerAPI.ReviveByItem (calls `0x6d2d00`, C2S 5, thiscall on the session); the real
AcceptRevive binding is `0x850f20` (C2S 0x57). Details: re/notes/combat-natives.md.


## Revive in town, live (2026-12-18)

- `0x5cab40(param)` builds **C2S 0x04, 6 bytes `{u16 4, u32 param=0}`**, then sends it through `send_game_data 0x8c1040`. A timer map (`0x4c8810(4)`) throttles it.
- The Payload sends the same 6 bytes itself (verb `revive`), only while bit 7 of `host+0x764` is set.
- Live: the character was dead at (2690, −2729). It revived at the town point (2877, −2941) about 2 s later, with HP 35/307 and MP 25/226, and bit 7 cleared.
- HostMonitor sends it 5 s after a death. Auto Leveling then meditates and walks back.
