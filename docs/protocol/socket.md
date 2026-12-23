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
| `status` | `{"type":"status","status":{session, gathering, challenge, position, ...}}` |
| `relog` | `{"type":"ok"}` — close and log in again now |
| `route.start` / `route.stop` | `{"type":"ok"}` |
| `route.layers` `{trails, avoid}` | `{"type":"ok"}` — trails (`[[x, z(, height)], …]`) and avoid zones drawn on the Route UI (`scripts/route-ui`); the next flight goes round the zones along the trails |
| `tk.start` / `tk.stop` | `{"type":"ok"}`, or `error` unless `[account] mode = "tk"` (docs/design/phase-0.8-tk.md); `tk.stop` stops at once |
| `event` `{event, fields}` | appended to the Account's event log; rejected unless declared in `core/observability/events.toml` |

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
(re/notes/booth.md). `booth.sell` sells our pack stacks to the open booth's wanted list
(`tcg booth-sell --owner ID [--item T,...]` opens, sells, checks the money, retries once).
`booth.buy` `{tid, count, max_price}` buys from the cheapest stack of the open booth, never above `max_price` a unit
(`tcg booth-buy --owner ID --item T --count N --max-price P`; sent once, never repeated). `fly.refuel` `{tid, count}` puts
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
