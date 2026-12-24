# Daemon socket protocol v1 (app, CLI, AI ⇄ Daemon)

One Unix domain socket per Account: `<run_dir>/account-N.sock` (mode 0600). JSON, one object
per line, every object has `type`. The Daemon is the single owner of state (ADR 0004).

## Handshake

```json
→ {"type":"hello","protocol":1,"role":"cli|challenge-solver|app","name":"tcg-captcha"}
← {"type":"hello","protocol":1,"account":1}           // or + "error", then closed
```

Only one `challenge-solver` is active; a new one replaces the previous.

## Requests

| → type | ← reply |
|---|---|
| `status` | `{"type":"status","status":{session, gathering, challenge, position, ...}}`; with a mount in the corral, `mount` `{riding, slot, name, species, level, loyalty, hunger, alive}` (`hunger` 0 = fed) |
| `relog` | `{"type":"ok"}` — close and log in again now |
| `route.start` / `route.stop` | `{"type":"ok"}` |
| `route.layers` `{trails, avoid}` | `{"type":"ok"}` — trails (`[[x, z(, height)], …]`) and avoid zones drawn on the Route UI (`scripts/route-ui`); the next flight goes round the zones along the trails |
| `tk.start` / `tk.stop` | `{"type":"ok"}`, or `error` unless `[account] mode = "tk"` (docs/design/phase-0.8-tk.md); `tk.stop` stops at once |
| `quest.list` | `{"type":"quest.list", active, finished, failed, …}` — plus `candidates` and `rejected`, or with `[quest] active_only` `work` `{working, ready, blocked}`: `{task, step, name, state, reason?, retry_in_s?, distance_m?, teleport? {hops, fee}}` (`needs_teleport`: the trip is worth teleporters, which the user decides) as of the last look while Auto Quest runs |
| `event` `{event, fields}` | appended to the Account's event log; rejected unless declared in `core/observability/events.toml` |

## Jobs (mode `farm`)

What a person or an AI asks the character to do (`tcg quest …`, `tcg go`, `tcg job`, `tcg watch`,
`tcg stop`). One job at a time; `job.start` answers at once, the outcome is read back from memory.
A job is `{id, kind, what, state, seconds, reason?, result?}`, state `running`, `paused` (the user
steers the character; it goes on after `resume_delay_s` of calm), `done`, `failed` or `cancelled`.

| Request | Reply |
|---|---|
| `job.start` `{kind: "accept"\|"deliver"\|"do", task, choice?, teleport?}` | `{"type":"job", job}` — `do`: accept when needed, objectives, hand-in. `result`: level, exp, `exp_gained`, `items_gained`. Needs `[quest] active_only` |
| `job.start` `{kind: "go", x, z \| npc \| task, fly?, walk?, teleport?}` | `{"type":"job", job}` — `x`, `z` in world units; `npc` a tid or a name (more than one match: `error` with `candidates`); `task`: its next step, or its giver. Flies when a flight item is worn and it is over 60 m away. `needs_teleport`: `error` with the route and fee, unless `teleport` or `walk` |
| `job.start` `{kind: "teleport", to, dry_run?}` | `{"type":"job", job}` — `to`: an activated waypoint, by index or name. Walks to the teleporter, pays and goes on. `dry_run`: `{"type":"dry_run", what {route, fee}, gold}`, nothing is done |
| `job.start` `{kind: "equip", slot \| item, dry_run?}` | `{"type":"job", job}` — a bag slot, or an item by tid or name. `result` `{worn, equipment_slot, replaced?}`; `failed` `not_worn` when it does not show in the equipment in 6 s |
| `job.start` `{kind: "use", slot \| item, dry_run?}` | uses one item of the bag. `result` `{used, left}`; `failed` `nothing_used` when the bag has no fewer in 6 s |
| `job.start` `{kind: "points", str?, agi?, int?, vit?, dry_run?}` | spends free attribute points. `result` `{attributes, free_points}`; `failed` `not_added`. `dry_run`: `what {spend, free_points, after}` |
| `job.start` `{kind: "buy", npc, item, count?, dry_run?}` | goes to the NPC and buys, both by tid or name. `what` has `unit_price` and `cost` (from the Client's data); `result` `{bought, gold, gold_spent}` is what memory shows. Refused without the gold, a free bag slot or a known price |
| `job.start` `{kind: "kill", monster, count?, dry_run?}` | Auto Farm on that monster only, over its spawns within `hunt_range_m`. `result` `{killed, wanted}`; `failed` `no_kill` after 10 min without one |
| `job.start` `{kind: "event", task, cycles?, at?: [x, z], pick?: "near"\|"points"}` | a public quest (Trincheira: 20759) cycle after cycle: accept, hunt what counts in the server's stage, hitting what others fight too, back to the NPC, again. `at` (map coordinates): each stage starts at the spawns nearest to it. `pick`: attack the nearest monster (default), or the one with the best points per HP and way. `cycles` 0: until `tcg stop`. `result` `{stage, doing, points, class_rank, cycles_done, last_cycle {points, class_rank, gained}}`; events `public_quest.stage`, `public_quest.cycle` |
| `job.start` `{kind: "learn", skill \| all, dry_run?}` | the next level of a skill (id or name), or with `all` everything it can pay now, attacks first: goes to the nearest trainer of the class. `what` has `lessons`, `spirit`, `gold` and the `trainer`; `result` `{learned, spirit, gold, gold_spent, refused?}`, read from the host's skills. Refused with `missing` (level, spirit, gold, cultivation, skill, book). Needs a Payload with `learnskill` |
| `job.start` `{kind: "hatch", slot \| item?, dry_run?}` | hatches a pet egg (the only one of the bag when none is named) at the nearest pet NPC. `what` has `needs_level`, `cost`, `gold`, `corral {slots, used}` and the `npc`; `result` `{hatched, corral_slot, gold_spent}`, read from the corral. Refused with `missing` (level, class, gold, corral, npc_in_reach); the dry run shows them too. Needs a Payload with `hatch` |
| `char.state` | level, exp, class, attributes, free points, HP, MP, gold, `equipment`, `bag`, `quest_items` (`{slot, item, name?, count, wearable?}`; `name` is missing for mounts, wings and boxes) |
| `quest.rewards` `{task}` | `awards` per step `{step, exp, gold, choose, chosen?, rewards [{choice, items, random}]}`; a wearable item has `requires`, `can_wear`, `missing?`, `slot`, `replaces?` |
| `quest.why` `{task}` | `state` `available`, `active` (with `steps`), `blocked` (cannot be accepted) or `not_for_us` (the bot cannot do it), every `reasons` entry `{reason, blocks_accept, needed?, has?, missing?}`, and the `giver` |
| `quest.suggest` `{minutes?, range?, speed?, kill_s?}` | the order with the most exp in that time (60 min, 240 at most), one Task at a time, counting level-ups that open others: `order [{task, name, active, exp, minutes, level_after, exp_after, stops, needs_choice?}]`, `exp`, `exp_per_minute`, `level_after`, and the `assumptions` behind the estimate |
| `npc.list` | service NPCs loaded now, nearest first `{npc, name, map, distance_m, shop}` |
| `npc.shop` `{npc}` | `goods [{item, name, price?, can_wear?}]`; no `price`: not known, cannot be bought by command |
| `mobs.list` `{near?}` | monsters loaded within `near` m (100): `{monster, name, level, distance_m, map, full_hp, aggressive, hp?, max_hp?}`; `hp` only for those the server told (the target) |
| `skill.list` `{all?}` | `learned`, what can be learned `now` with its cost, and `later` (up to 10 levels ahead, or every one) with what is `missing` |
| `teleport.list` | activated waypoints, nearest first: `{index, name, map, distance_m, teleports, fee?, hops?}`; `teleports` false: no route pays off or can be paid |
| `job.status` `{id?}` | `{"type":"job", job}`, the last one by default |
| `job.stop` | `{"type":"ok"}` — cancels the job, Auto Quest and Auto Farm |
| `quest.state` | `{"type":"quest.state", level, exp, exp_to_level, map, phase, tasks, job?, …}`; a task is `{task, step, name, state: working\|ready\|blocked, doing, exp, next {npc\|monster, name, map, distance_m}, kills?, reason?, choices?, teleport?}`; `map` is in map coordinates. No `tasks`: not readable now |
| `quest.only` `{tasks}` | Auto Quest works on these only; empty: all |
| `quest.choose` `{task, choice}` | the 0-based reward to take; kept for the next runs |

`dry_run` answers `{"type":"dry_run", what}` and does nothing; a job without one refuses it.

`tcg watch [--timeout 50]` polls `quest.state` and returns at the first change worth knowing (a job
over or paused, a Task closed, ready or blocked, all done, level up, death, stuck), or at the timeout.

## Party

```json
→ {"type":"party.state"}
← {"type":"party.state","player":{"id":578753,"name":"heliowb"},
   "team":{"leader":590465,"members":[{"id":590465,"name":"heliowbgod"},{"id":578753,"name":"heliowb"}]},"team_invites":[]}
→ {"type":"party.invite","id":590465}     ← {"type":"party.invite","id":590465,"sent":true}
→ {"type":"party.accept","from":578753}   ← {"type":"party.accept","from":578753,"sent":true}
→ {"type":"party.leave"}                  ← {"type":"party.leave","sent":true}
```

`status` carries the same `player`, `team` (leader 0: no party) and `team_invites` (`{from, name, seq}`; the Client drops
one after 20 s). `party.accept` takes only an invite of the player in `from`, never anybody else's, and answers
`sent: false` with an `error` when there is none. `sent` is not success: read `team` again. They work while an activity
runs. CLI: `tcg party [state] | invite ID | accept --from ID | leave` ([party.md](../../re/notes/party.md)).

## Player booths

```json
→ {"type":"booth.open","owner":555024}   ← {"type":"booth.open","sent":true}
→ {"type":"booth.read"}
← {"type":"booth.read","selling":[{"slot":1,"tid":808,"count":41,"price":7900}],
   "buying":[{"slot":3,"tid":808,"count":100,"price":7075}]}
→ {"type":"booth.sell","tids":[808,803]}   (empty or no tids: everything the booth wants)
← {"type":"booth.sell","sent":true,"items":[{"tid":808,"pack_slot":12,"count":34,"price":7075}],
   "expected":240550,"money_before":16782}
```

`booth.open` sends the NPC hello on the owner (the market search's `owner`); the character must
stand next to the booth and the activity be stopped. `booth.read` reads the last booth opened
(re/notes/booth.md). `booth.buy {tid, count, max_price}` buys from the open booth, never above `max_price` a unit
(`tcg booth-buy --owner ID --item TID --max PRICE`). `booth.sell` sells our pack stacks to the open booth's wanted list
(`tcg booth-sell --owner ID [--item T,...]` opens, sells, checks the money, retries once).
`fly.refuel` `{tid, count}` puts
stones of the pack into the flyer worn and gives its charge; with no tid it only reads (`tcg refuel`).

## Challenge solving

```json
← {"type":"challenge.solve","challenge_id":"C20261217-121212","attempt":1,"number":3,"pid":782160,
   "image_path":"/…/runs/account-2/challenge/C20261217-121212-1.ppm",
   "image_rect":[672,421,256,64],"dialog_rect":[640,363,320,340]}
→ {"type":"challenge.answer","challenge_id":"…","attempt":1,"code":"MA32N","model":"opus","latency_ms":2900}
→ {"type":"challenge.error","challenge_id":"…","attempt":1,"model":"opus","error":"…"}
```

With the Payload, the Daemon asks it for the Challenge texture as a PPM file (`captcha` verb);
`image_path` is that white-box image, read without screen or focus. Without it (Bridge, or if
the PPM does not appear in time) the solver falls back to a screenshot: rects are Client pixels
(the X11 window), `pid` is the Account's Client process, and it captures only that window
(switching to its workspace and focusing when needed), failing when it is not on screen or is
covered by a floating window. Stale answers (other id/attempt) are ignored. The
Daemon types the code with `SetItemText` and confirms with `OnCommand("confirmar")` after the
dialog has been open ≥ 1.5 s; if the dialog stays open 3 s later it asks again (max 4).
