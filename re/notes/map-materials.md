# Map materials (TC144 materiaismapa, S2C/C2S 1120)

Build 2457. Static analysis of the original exe (Ghidra, `/tmp/re/proj`). Nothing here was
checked live yet. Tags: **[code]** = read from disassembly/decompile; **[hyp]** = inference.

The world map (`Win_WorldMapDetail`, `CDlgWorldMap`) asks the server for the Mines inside the
visible map rectangle. The server answers with a flat list of `(tid, x, z, seconds)`. The client
copies it into a fixed global array. That array is what an external reader should walk.

## Functions

| Address | Role |
|---|---|
| `0xa6a400` | S2C 1120 handler `(?, u8* data, u32 len)` [code]. Not a Ghidra function (no direct xref): it is only reachable through the registration record at `0x1080878`. |
| `0xa69f20` | `__fastcall store(staging* ecx, int now_ms edx)` [code]. Copies staging into the Mine tables. The handler tail-jumps here with `ecx = 0x1135210`. |
| `0xa6adb0` | Per-frame world map overlay `(?, int world_id, map_ctx*)`, called from `0x734640` (map render) [code]. It sends the C2S request, filters visible Mines, draws icons and countdowns. |
| `0xa6b6c0` | Tooltip builder, called from `0x737ad0`. Produces name / "Requer nível %d" / "Disponível agora" / "Renasce em %s" [code]. |
| `0xa69c00` | Formats ms as `%02d:%02d`, or `%d:%02d:%02d` when 3600 s or more (rounds up to whole seconds) [code]. |
| `0xa6a5d0` | Demo generator. It fills staging with fake Mines and calls `0xa69f20`. Only active with the command line flag `tc144materiaismapa:demo` (`0xa69cf0`) [code]. |
| `0xa6bf70` | Feature config parse (server version 1, world ids `0x113b620[8]`, count `0x113b648`, enable `0x113b655`, refresh cap `0x1080874`). It calls `0xa69e90` (reset) [code]. |
| `0xa69e90` | Clears the list and the request state. Also called by `0xa6c190` (disable) [code]. |
| `0xa69d20` | `world_enabled(world_id)`: true if the id is in `0x113b620[0..count)`. In demo mode only 1, 0x79 and 0x7a count [code]. |
| `0xbad950` | Client clock in µs, normally QPC-based (`QPC*1e6/freq`). `timeGetTime` or local time are used only if `0x115789d` / `0x115789c` are set [code]. |

Registration record `0x1080878` [code for the values; field meaning is hyp]:
`{ opcode 0x460, 0x26, min_len 2, max_len 0x3206 (= 6 + 8*1600), handler 0xa6a400 }`.

## S2C 1120 payload [code]

All fields are little-endian. The packet is accepted only if the feature is enabled (`0x113b655`)
and not in demo mode.

| Off | Type | Field |
|---|---|---|
| 0 | u8 | version, must be 1 |
| 1 | u8 | kind: 1 = list, 2 = stop (len must be 2) |
| 2 | u16 | world id (kind 1) |
| 4 | u16 | count N, at most 1600; len must be exactly `6 + 8*N` |
| 6+8i | u16 | Mine tid |
| +2 | i16 | x, whole metres in world coordinates |
| +4 | i16 | z, whole metres |
| +6 | u16 | seconds until respawn (0 = available now) |

If the packet is malformed, the client logs this line once per session (flag `0x113b654`):
`TC144 materiaismapa: S2C 1120 malformado ...`. Valid packets are never logged, so the log is not
a usable data source.

`kind 2`: sets `0x10d5065 = 1` (no more requests), `0x112d3d3 = 0`, count `0x112d50c = 0`.

Staging buffer `0x1135210` [code]: `+0 kind`, `+4 world_id`, `+8 count`, then N entries of
16 bytes at `+0xc`: `{i32 tid, i32 x, i32 z, i32 secs}`. The next packet overwrites it. Prefer the
tables below.

## Storage (what to read) [code]

**Instance list** (one entry per Mine in the last answer):

- `count = i32 @ 0x112d50c` (0..1600)
- `entries @ 0x112d510`, stride `0xc`:
  - `+0x0 i16 x`: world x in metres
  - `+0x2 i16 z`: world z in metres
  - `+0x4 i16 type_idx`: index into the type table
  - `+0x8 i32 deadline_ms`: `secs*1000 + now_ms` at the time the packet arrived. **0 = available.**
    Never 0 when respawning (forced to 1).
- `world_id = u32 @ 0x112d484`
- `valid = u8 @ 0x112d3d3`: 1 after a list arrives, 0 after reset or stop

**Type table** (one entry per distinct tid; it only grows, max 128; it is not cleared by reset):

- `count = i32 @ 0x113b64c`
- `entries @ 0x10d5090`, stride `0x18`:
  - `+0x00 i32 tid`
  - `+0x04 i32 icon index`: result of `0x7de6d0(2, path)`, the iconset slot
  - `+0x08 AWString*`: name, default `"Mina %d"`, or the name from elements
  - `+0x0c AWString*`: secondary name. The tooltip prefers it when non-empty and shows `+0x08` greyed if different.
  - `+0x10 i32`: required level. It is MINE_ESSENCE `+0x4c`, read via elements `game+0x224`, type 0x50. Shown as "Requer nível %d" when greater than 1.
  - `+0x14 u8`: icon valid

`AWString` empty sentinel `0x10d8168`. The data pointer points to UTF-16 text. Per the client
string code, the length is the i32 at `ptr-8` [hyp].

**Visible subset** (screen coordinates, rebuilt each map frame; only meaningful while the map is
open): `count = i32 @ 0x113b640`, `entries @ 0x1132010`, stride 8:
`{i16 sx, i16 sy, i16 inst_idx, u8 respawning}`.

## Remaining time [code]

- Draw and tooltip compute `rem_ms = deadline_ms - now_ms`. `now_ms = (i32)(bad950()/1000)`.
  - "Disponível agora" when `deadline == 0` or `rem_ms < 1`.
  - Otherwise the countdown `0xa69c00(rem_ms)`.
- The client never refreshes `deadline` locally. It counts down until the next packet replaces
  the list.
- For an external reader, `now_ms` is the client's QPC clock in ms, truncated to 32 bits. Under
  Wine, QPC frequency is normally 10 MHz and QPC follows the host monotonic clock [hyp]. So
  `now_ms ≈ CLOCK_MONOTONIC(_RAW) in ms + offset`, and the offset must be calibrated.
- Clock anchors in process memory (all `i32` ms in the same clock) [code]:
  - `0x10d506c`: time of the last map frame. Updated every frame while the map overlay draws.
  - `0x113b650`: the same frame time, used by the tooltip.
  - `0x10d5068`: time of the last C2S request.
  - QPC frequency (u64): `0x1160650`.
- Simplest calibration (hyp, verify live): with the map open, compare `i32 @ 0x10d506c` with the
  host monotonic ms to get the offset. After that, `rem_s = (deadline - (mono_ms + offset)) / 1000`.

  Alternative when the map is not open: right after the list changes, `deadline ≈ secs*1000 + t_recv`.
  `t_recv` is slightly after `0x10d5068` (the request time). So `rem ≈ (deadline - req_time)/1000 - (time elapsed since the request)`.

## Request (C2S 1120) [code]

The request is sent from `0xa6adb0` at `0xa6b159`: `send(0x460, buf, 10)` via `0x93c220`.
Payload: `u8 1, u8 1, i16 x_min, i16 z_min, i16 x_max, i16 z_max`. These are the world
coordinates of the visible map rectangle (screen → world via the map context, rounded with floor(+0.5)).

The request goes out only when all of the following hold:

- The world map overlay is drawing, i.e. the map dialog is open. Nothing is requested while the map is closed.
- The feature is enabled (`0x113b655`, server feature bit `0x010ea57c & 0x40`).
- `world_enabled(world_id)`.
- The map shows the current world (`0xa01b30()`, i.e. `world+0x90`, equals `world_id`).
- No stop flag (`0x10d5065 == 0`).
- And one of:
  - this is the first request;
  - more than 2.5 s since the last request and the rect changed (pan/zoom);
  - the map was reopened after a gap of more than 1 s and at least 5 s passed since the last request;
  - the refresh cap `0x1080874` (seconds, default 30, 0..3600 from config) has elapsed.

Rect size [runtime, account 2, 2026-12-21]: the server leaves a request unanswered when the rect
is too wide. 2300 x 1250 m got no answer (list stayed invalid); 2200 x 1250 and 2000 x 1250 were
answered. The exact limit is a hyp; the Daemon asks for at most 2000 m per side
(`game::mapRequestRect`), centered on the character when the Route rect is wider.

So the list covers only what the server returns for the requested rect. With the map fully
zoomed out, that should be the whole map. Whether the server filters by rect is a hyp; the client
code does not care. While the map stays open, the list is refreshed about every `cap` seconds.

## External reader recipe

1. Check `u8 @ 0x112d3d3 == 1` and `u32 @ 0x112d484 == world+0x90` (current world).
2. `n = i32 @ 0x112d50c`, clamp to 0..1600. For each `i`:
   - `e = 0x112d510 + 12*i`
   - read `x = i16 @ e`, `z = i16 @ e+2`, `t = i16 @ e+4`, `dl = i32 @ e+8`
3. Look up the type: `tid = i32 @ 0x10d5090 + 0x18*t` (check `0 <= t < i32 @ 0x113b64c`). Use
   `recursos.tsv` / `mines.tsv` for the name and group.
4. Available if `dl == 0`. Otherwise `rem_ms = dl - now_ms`, where `now_ms` is calibrated as above.
   Available if `rem_ms <= 0`.
5. Data is only as fresh as the last answer. Without the map open there is no refresh, so the
   countdowns go stale but deadlines stay valid. Respawns after that point are only visible as
   `rem <= 0`.

## Open questions

- Live check that `0x112d510` holds sensible x/z (Floresta: x 2002..3026, z -3504..-2480) and tids from `recursos.tsv`.
- Whether the server filters by rect. Compare N at full zoom-out and zoomed in.
- Clock offset: does `i32 @ 0x10d506c` track `CLOCK_MONOTONIC_RAW` ms (mod 2^32) with a constant offset?
- Meaning of `0x26` in the registration record. Calling convention of the handler's first arg.
- Whether the server sends unsolicited 1120 packets (for example on respawn). The client handles them the same way.
- A ~10-byte C2S request could also be sent by a Payload (`0x93c220(0x460, buf, 10)`) to refresh without opening the map. Not tried.

## Proposed symbols.toml entries

```toml
# ---------------------------------------------------------------- map materials (TC144 materiaismapa)
[functions.mapmat_s2c_handler]
address   = 0xa6a400
signature = "void handler(void* ?, const u8* data, u32 len)"
status    = "hypothesis"
found_by  = "disasm; registration record 0x1080878 {0x460,0x26,2,0x3206,0xa6a400}; malformed-string xref 0xa6a5aa"
note      = "re/notes/map-materials.md"

[functions.mapmat_store]
address   = 0xa69f20
signature = "void __fastcall store(staging* ecx, int now_ms /*edx*/)"
status    = "hypothesis"
found_by  = "decompile; tail-jumped from 0xa6a59a and called by demo 0xa6a5d0"
note      = "re/notes/map-materials.md"

[functions.mapmat_overlay]
address   = 0xa6adb0
signature = "void __fastcall overlay(?, int world_id, map_ctx*)"
status    = "hypothesis"
found_by  = "decompile; sends C2S 0x460 (10 bytes) at 0xa6b159; caller 0x734640"
note      = "re/notes/map-materials.md"

[functions.mapmat_tooltip]
address   = 0xa6b6c0
status    = "hypothesis"
found_by  = "decompile; strings 0xe6be48 'Disponível agora', 0xe6bfcc 'Requer nível %d'"

[functions.client_clock_us]
address   = 0xbad950
signature = "i64 clock_us(void)  /* QPC*1e6/freq */"
status    = "hypothesis"
found_by  = "decompile"

[globals.mapmat_count]
address  = 0x0112d50c
type     = "i32 (0..1600)"
status   = "hypothesis"
found_by = "decompile 0xa69f20/0xa6adb0"
note     = "re/notes/map-materials.md"

[globals.mapmat_entries]
address  = 0x0112d510
type     = "MapMine[1600], stride 0xc"
status   = "hypothesis"
found_by = "decompile 0xa69f20/0xa6adb0/0xa6b6c0"
note     = "re/notes/map-materials.md"

[globals.mapmat_world_id]
address  = 0x0112d484
type     = "u32"
status   = "hypothesis"
found_by = "decompile 0xa69f20"

[globals.mapmat_valid]
address  = 0x0112d3d3
type     = "u8"
status   = "hypothesis"
found_by = "decompile 0xa69f20/0xa6a400/0xa69e90"

[globals.mapmat_types]
address  = 0x010d5090
type     = "MapMineType[128], stride 0x18"
status   = "hypothesis"
found_by = "decompile 0xa69f20"

[globals.mapmat_type_count]
address  = 0x0113b64c
type     = "i32 (0..128)"
status   = "hypothesis"
found_by = "decompile 0xa69f20"

[globals.mapmat_last_frame_ms]
address  = 0x010d506c
type     = "i32, client clock ms"
status   = "hypothesis"
found_by = "decompile 0xa6adb0 (clock anchor while map open)"

[globals.mapmat_last_request_ms]
address  = 0x010d5068
type     = "i32, client clock ms"
status   = "hypothesis"
found_by = "decompile 0xa6adb0"

[globals.mapmat_refresh_cap_s]
address  = 0x01080874
type     = "i32 seconds (default 30)"
status   = "hypothesis"
found_by = "decompile 0xa6bf70/0xa6adb0"

[structs.map_mine]
status = "hypothesis"
note   = "re/notes/map-materials.md"
[structs.map_mine.fields]
x           = { offset = 0x0, type = "i16", status = "hypothesis" }
z           = { offset = 0x2, type = "i16", status = "hypothesis" }
type_idx    = { offset = 0x4, type = "i16", status = "hypothesis" }
deadline_ms = { offset = 0x8, type = "i32 (0 = available)", status = "hypothesis" }

[structs.map_mine_type]
status = "hypothesis"
[structs.map_mine_type.fields]
tid        = { offset = 0x00, type = "i32", status = "hypothesis" }
icon       = { offset = 0x04, type = "i32", status = "hypothesis" }
name       = { offset = 0x08, type = "AWString", status = "hypothesis" }
name2      = { offset = 0x0c, type = "AWString", status = "hypothesis" }
req_level  = { offset = 0x10, type = "i32", status = "hypothesis" }
icon_valid = { offset = 0x14, type = "u8", status = "hypothesis" }
```

## Live check (2026-12-17, world 1, map opened fully zoomed out for ~10 s)

- Recipe confirmed: `valid=1`, `world_id=1` = `world+0x90`, 334 entries, x 1041..2987,
  z -3400..-1540 (Floresta island and the mainland north of it: the server is not limited to
  the island). All 29 tids are in the Mine catalog; type table lookup correct.
- Clock: `i32 @0x10d506c` (last map frame) equals host `CLOCK_MONOTONIC` ms (offset ~0 under
  Wine), so `rem_ms = deadline - monotonic_ms` with no calibration.
- 254 available / 80 respawning, remaining 0..~590 s.
- Still open: rect filtering when zoomed in; refreshing without opening the map (Payload C2S).
- Payload request (2026-12-17): `send_packet` `0x93c220` with `ecx = 0x460`, `edx = buf`,
  push `10`, caller pops; buf `{1, 1, i16 xmin, zmin, xmax, zmax}`. Sent from the UI thread with
  the map closed: the list arrived (119 Mines for x 2100..3050, z -3450..-2700). **The server
  filters by the rect.** `last_request_ms` stays 0 (only the map overlay writes it).
