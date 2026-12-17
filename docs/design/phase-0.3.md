# Phase 0.3: Route Area optimized by the server's Mine list

Decisions from the design session (2026-12-17). Terms: GLOSSARY.md.

1. **Route = Route Area** (polygon in the Account TOML) over the west of the Floresta island.
   The polygon is drawn over the game's own map tiles with the server's Mines and adjusted with
   the user. Route Waypoints remain only as fallback patrol when the Mine list is unavailable.
2. **Choice**: always an *available* Mine inside the Area, by best Materials per hour
   (travel + gathering time), with optional per-category weights (default 1). With none
   available: walk to the Mine that respawns first and wait next to it.
3. **Data**: the server's map Mine list (S2C 1120, re/notes/map-materials.md), validated live.
   The Payload sends the same C2S 1120 request the world map sends (rect of the Route Area,
   about every 30 s) so the map never has to be open. Mines seen nearby (object list) correct it.
   Respawn history per Mine type is recorded.
4. **Safety (detect only)**: HP and death from memory; damage → event, death → Incident, stop,
   recover. Inventory free slots: low → notify, full → stop + Incident. Combat, storage and
   forbidden zones are future phases.
5. **Statistics** per Route Session and time window; Route Lap retired.
6. **Delivery**: branch `phase-0.3`; order: Payload list request → Route Area + choice →
   HP/death/inventory → polygon with the user; short live test per step; tag `v0.3.0`.
