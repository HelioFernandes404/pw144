# Login dialogs

## Win_PwdHint — "Lembre-se: Troque sua senha regularmente"

- [runtime 2026-12-21, account 2] Shown over the character list after login; while it is up the
  autologin never enters the world (4 relogins failed in a row, `session.relogin_failed`).
- [decomp] Class `CDlgPwdHint` (vtable `0xe1f5e8`, xml `pwdhint.xml`, name string `0xe103a8`).
  Its command map (filled by the static initializer `0x43f9b0`): `IDCANCEL` and a second
  command (`0xdf69ac`, presumably `IDOK`) both go to `0x5a5b30`, the generic close.
  `0x7701d0` / `0x805f60` hide it when the login page or a relogin starts.
- The Daemon closes it with `command Win_PwdHint IDCANCEL` (`features::decideLogin`).
  [runtime 2026-12-22, account 1: closed it in one try]

## Why the native autologin stops

- [decomp] Server list: `0x80a4b0` skips it only if the user is in `userdata/accounts.txt` with a
  server (`0x810240` = recorded accounts; accounts 2 and 3 have none). Otherwise it loads
  `userdata/currentserver.ini` (`0x813b70`) into the current server index and shows `Win_LoginServerList`.
  The `area:` argument plays no part here.
- [asm] `Win_LoginServerList` "confirm" (`0x76e8f0`) does nothing unless the list box has a selected
  line; "IDCANCEL" (`0x76e890`) hides the list and logs in on the current server if there is one.
  Both forward "confirm" to `Win_Login` when the command line had credentials.
- [decomp] Character list: `0x805bb0` runs when the last role arrived, selects the last played
  character and calls `0x805d30`, which enters the world only if `role:` equals a character name
  (case-insensitive), once per start (flag `0xf3e432`, cleared by any login error in `0x80a3c0`).
  With `role = ""` it never enters: the login waits for a person.
- [decomp] `Win_Manage` commands go to `Win_Select` (`0x804870`); map filled by `0x43fdc0`:
  "confirm" -> `0x771210` (enter world), "char<n>" -> `0x771b00` (select role page + n - 1).
- [decomp] A refused login logs `CECGameSession::OutputLinkSevError(iRetCode=%d)` (`0x8c0f50`) and
  shows `MsgBox_LoginFail`; the Client stays there.
- [runtime 2026-12-22, account 1 with an empty `accounts.txt` and `role = ""`] The Daemon sent
  `Win_LoginServerList confirm`, `Win_PwdHint IDCANCEL`, `Win_Manage confirm`: in world in 24 s.
- Not verified live: "char<n>", the "IDCANCEL" path of the server list, a refused login.
