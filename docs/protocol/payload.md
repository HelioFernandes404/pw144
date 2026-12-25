# Payload protocol v1 (Daemon ⇄ Payload)

The Payload is `version.dll` in the Account's Client copy (proxy of system32 `version.dll`,
ADR 0006), loaded with `WINEDLLOVERRIDES=version=n,b`. It is dormant unless
`TCG_PAYLOAD_PORT` is set. The Daemon listens on `127.0.0.1:<payload_port>` (default
`47100 + account id`); the Payload connects and reconnects every 2 s.

## Framing

`u32 length (little-endian)` of `[u8 type][body]`; body is UTF-8, fields separated by tabs.
Frames over 1 MiB close the connection.

| type | direction | body |
|---|---|---|
| 1 hello | Payload → Daemon | `tcg-payload\t<protocol=1>\t<pid>\t<version>` |
| 2 command | Daemon → Payload | `<seq>\t<verb>\t<args...>` — verbs as in [bridge.md](bridge.md) |
| 3 state | Payload → Daemon, every 500 ms | `<ready 0\|1>\t<challenge_visible 0\|1>\t<last_seq>\t<last_error>` |

## Semantics

- `ready` = the Payload verified build 2457 (mapped code at every called address and the
  navigator patch bytes). Until then it executes nothing and the Daemon treats it as absent.
- Commands are queued and run on the Client's UI thread (subclassed main window procedure),
  one per window message, so `SetItemText` and `OnCommand` never share a frame.
- Native calls: [re/notes/native-calls.md](../../re/notes/native-calls.md).
- The Daemon treats the Payload as dead when no `state` arrives for 5 s.

## `flyto <x> <z> <y>`

In flight only: a straight 3D line to the point, height included (`moveto` keeps the current height).
Errors: `not flying`, `cannot move now`, `busy`. [flight.md](../../re/notes/flight.md).

## `npcsell <item tid> <pack slot> <count> <unit price>`

Sells one stack of the main pack to the NPC greeted with `npchello` (C2S 0x25 service 2, `0x507880`). The caller checks that
the slot holds that item; the price is the item's own (`item+0x1c`).

## `pvp <1|0>`

PvP (PK) mode on or off, from level 30 (C2S 0x52 / 0x53). While it is on every source of exp gives this server's bonus.

## `stone <pack slot> <item tid> <waypoint id>`

Uses a "Pedra de Teleporte" of the main pack and goes to an activated waypoint: C2S 0x6d, 14 bytes, as 0x5ed400 builds it
([quest-awards.md](../../re/notes/quest-awards.md)). Success is seen by the position.

## `teaminvite <player id>`, `teamagree <inviter id> <sequence>`, `teamleave`

Party packets C2S 0x1b, 0x1c and 0x1e ([party.md](../../re/notes/party.md)). The Payload does not check whose invite it
is: use the Daemon's `party.accept`, which does. Success is seen in the party itself.

## `learnskill <skill id>`

After `npchello` at a trainer: learns the skill, or its next level. Error `cannot learn: <n>` when the
Client's own check refuses (1 spirit, 2 level, 4 class, 6 gold, 7 cultivation, 8 book, 9 another skill
first, 11 top level). The server's answer shows in the host's skills. [skills.md](../../re/notes/skills.md).

## `eventbuy <tid> <record> <price slot>`

Buys one item of the event shop with Gold Evento (host `event_gold`, hundredths). `record` is its place in
`data/gshop1.data`, from 0. No answer of its own: the bag and `event_gold` show it. [event-shop.md](../../re/notes/event-shop.md).

## `hatch <pack slot> <egg tid>`

After `npchello` at an NPC that hatches pets: C2S 0x25 service 0x1c, as the hatch dialog sends it. The Payload checks
nothing: use the Daemon's `hatch` job, which does. Success is a new pet in the corral. [pet.md](../../re/notes/pet.md).

## `mount <corral slot>`, `dismount`

Summons the pet of that slot (a mount is ridden at once) or recalls it, through the Client's own functions.
They only ask: the server's answer shows in the host (`riding`). Errors: `already riding`, `flying`, `no pet in
that slot`, `summon refused` (fighting, dead pet, busy), `not riding`, `recall refused` (in a jump or a fall). A pet
is fed with `useitem` on its food while it is out. [pet.md](../../re/notes/pet.md).

## `captcha <path> <width> <height>`

White-box Challenge image: locks the `Img_Captcha` `A3DTexture` (A8R8G8B8), copies it and writes a
PPM `P6` RGB file atomically (`.tmp` then rename) at `<path>`; a Unix absolute path is mapped to
Wine `Z:\...`. No screen capture or focus change. Errors: `no challenge dialog`, `challenge
dialog hidden`, `no challenge texture`, `challenge texture lock failed`, `cannot open`. See
[challenge-captchamina.md](../../re/notes/challenge-captchamina.md).

## `loginstate [role]`

Read-only; the state frame's result is `login 0` when the in-game UI is up, else `login 1` and, space
separated: server list visible, its selected line, its line count, saved server index, login page
visible, "connecting" visible, password hint visible, character list visible, roles received, role
count, selected role, entering the world, index of `role` (-1 absent), first role of the page.
`features::LoginDriver` turns it into dialog commands ([login-dialogs.md](../../re/notes/login-dialogs.md)).
