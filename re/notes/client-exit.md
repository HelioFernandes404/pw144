# Leaving the game so that the settings are saved

Client build 2457, 2026-12-23. A killed Client (SIGTERM/SIGKILL) loses every setting changed since the last save.

## The exit window

- [asm] `Win_Message2` ("Sair", OK / Cancelar, box "Forçar") is class `CDlgExit`: `0x7e370d` gets it by name, casts it to
  RTTI type `0x1093ba0` (`.?AVCDlgExit`) and keeps it at AUI manager `+0xaa0`. `Win_EscMenu` "quitgame" (`0x6fbc40`) shows it.
- [decomp] Its "confirm" (`0x608220`), with "Forçar" off and the session connected, makes a `CECPendingLogoutFull` (vtable
  `0xdfb844`, 5,000 ms) and calls `CECGameRun::SaveConfigsToServer` (`0x4c2bc0`). Result 2 = the request is on its way: the
  logout waits in the game run's list (`+0x17c`); any other result logs out at once.
- [decomp] The logout (`0x4835d0`) sends C2S `{u16 1, u32 0}`; 0 = leave the game, 1 = back to the character list (`0x483570`).
- [asm] The answer (`PlayerLogout`, type 0x45) goes to game run `+0xec`; `0x4c29b0` takes it on the next tick: 0 ends the game
  run and posts `WM_QUIT` (0x12), so the process ends by itself; 1 and 2 return to the character list / login.
- [decomp] `SaveConfigsToServer` is skipped by this server's build when the user settings of the character were not read
  ("TC144: ... skipped") and put off while a "Buff do Equilibrio" runs. It also runs by itself every `*0x10a7c30` seconds in the
  world (`0x4c0460`).
- The dialog command works without showing the window: see Runtime.

## What the Daemon does

`features::exitByWindow` sends `command Win_Message2 confirm` and waits up to 12 s for the process to end. Used by
`SessionSupervisor::leave()` for a requested relog and when the Daemon ends (SIGTERM, `--hours`); `tcgd --keep-client` keeps the game
open instead. Not tried on a lost connection, outside the world, or when the Payload is silent for 5 s. If the game does not end, a
relog kills it as before; at the Daemon's end it is left to whoever stops it. Event `client.exit`.

## Runtime (2026-12-23, account 3, standing in town)

- Relog: process gone 3.0 s after the command. `EC.log`: "Blacklist saved", "TC144: user settings sent to server (2476 bytes,
  settings block 568 bytes)", world left, "Log file closed successfully!".
- SIGTERM of the Daemon: 3.7 s, the same.
- Files written at the exit: `userdata/Layout/<role id>.ini`, `autopolicy/<role id>.ini`, `blacklist/<role id>.dat`,
  `SystemSettings.ini`. This character had no Layout file before, after several killed Clients.
- Next login: "TC144 barra: settings block read, 2472 bytes", "user settings block version 37, 568 bytes".
- Not tried: in combat (the server may hold the logout; the 12 s limit applies), and changing one setting and finding it again.
