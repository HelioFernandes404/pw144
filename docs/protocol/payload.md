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
