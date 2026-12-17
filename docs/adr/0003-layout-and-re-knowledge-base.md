# Layered layout with an independent RE knowledge base

The repo is split by layer, not by script: `core/` (C++: `platform/`, `game/`, `features/`, `apps/`, `inject/`, `tests/`), `ai/` (TypeScript), `app/` (UI), `bridge/` (interim Lua), `config/`, `reference/`, plus `re/` as an independent reverse-engineering knowledge base. `re/symbols.toml` is the single source of truth for addresses, structs and vtables (each with a status); `core/game/offsets.h` is generated from it and never edited by hand, and every discovery lands in `re/` in the same commit that first uses it. Only PW 1.4.4 is targeted, but offsets stay isolated because the server can ship a new client build.

## Consequences

- `features/` never references raw addresses; only `core/game` does.
- `ai/` never reads Client memory; it receives data from the Core through `docs/protocol/`.
