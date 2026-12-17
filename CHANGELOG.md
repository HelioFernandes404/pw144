# Changelog

All notable changes. Format: Keep a Changelog; versions: SemVer 0.x.

## [0.2.0] - 2026-12-17

### Added
- Payload: `version.dll` proxy (MinGW i686) loaded by the Client; TCP framed protocol to the
  Daemon; commands run on the UI thread through native calls (Pickup, auto move, SetItemText,
  OnCommand, IsShow) found by disassembling the Lua bindings; refuses to act unless build 2457
  and the navigator patch are verified.
- `PayloadExecutor` in the Daemon; `[client] executor = "bridge" | "payload"`;
  `tcg prepare-client` installs the Payload and leaves the Lua Bridge out in payload mode.
- `scripts/build-payload`; Ghidra helper scripts in `re/ghidra/`; `re/notes/native-calls.md`.

### Fixed (live smoke, 2026-12-17)
- Challenge image logged before its dialog is placed (`at (32,58)`): use the last placed
  position or `[challenge] image_at` (the first read had cropped the character name).
- Character crawled (~0.5 m/s) with the Client on a hidden workspace: the Daemon launches it
  with `DXVK_CONFIG` (no vsync wait, 60 fps cap).
- Payload mode presses the server list's "confirm" natively instead of the synthetic click.

### Validated live
- Logged-in session with `executor = "payload"`: native login confirm, Pickup, auto move,
  Challenge answer (SetItemText + OnCommand). The Lua Bridge stays as fallback executor.

## [0.1.0] - 2026-12-17

### Added
- C++ core (CMake, C++20, -Werror): memory reader over the Client object graph, Mine catalog,
  PCK archives, Client copy preparation (Pickup arity + navigator patches) — `tcg prepare-client`.
- `tcgd` Daemon, one per Account: session supervisor (native autologin, in-world/disconnect
  markers, relog backoff 60/120/300/600 s forever), Route/Gathering engine (detour to Mines,
  success from memory), Challenge coordinator (SetItemText/OnCommand), solver supervision,
  Unix socket API, `--observe` read-only mode.
- Observability: typed events from one schema (C++/TS/docs), daily JSON-lines logs (30 days),
  10 s snapshots, Incidents with full zstd memory dumps (100 GB cap).
- `tcg` CLI: status, stats, relog, route-start/stop, read-state, dump, pck.
- TypeScript Challenge solver on the Claude Agent SDK (`ai/packages/captcha`).
- Strict TOML Account profiles; lint gates and `scripts/check`; Catch2 and Vitest suites.
- `re/` knowledge base with `symbols.toml` generating `offsets.h`.

### Changed
- Lua Bridge reduced to a thin executor (protocol v1 files); all decisions in the Daemon.

### Removed
- Python tools (`nos.py`, `vigia.py`, `captchamina.py`, `preparar.py`), `pck.js`, Trilha UI
  (kept in tag v0.0.1).

## [0.0.1] - 2026-12-17
- Python/Lua prototype: gathering, CaptchaMina via Client functions, auto-reconnect.
