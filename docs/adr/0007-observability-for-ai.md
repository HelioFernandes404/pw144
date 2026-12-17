# Observability built for AI readers

Development is AI-driven, so observability targets machine readers first. Events are JSON lines with fixed fields, declared once in a single schema that generates the C++ and TypeScript types (emitting an unknown or malformed event is a compile error) and the event docs; no event is defined twice. Related events share an `attempt_id`/`lap_id`; the Daemon writes a full state snapshot every 10 s; `cli status`/`cli stats` answer in JSON.

Every Incident (disconnect, repeated failures, failed challenge, no gathering for 5 min) records the last 2 minutes of events and snapshots plus a **full** zstd-compressed memory dump of the Client, kept in `runs/incidents/` (outside git) under a 100 GB cap, oldest deleted first. Event logs rotate daily and are kept 30 days. Desktop notifications exist only for the user.

## Consequences

- Full dumps may contain credentials; they never enter git. Only small curated excerpts go to `re/dumps` as test fixtures.
