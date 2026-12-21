# Login dialogs

## Win_PwdHint — "Lembre-se: Troque sua senha regularmente"

- [runtime 2026-12-21, account 2] Shown over the character list after login; while it is up the
  autologin never enters the world (4 relogins failed in a row, `session.relogin_failed`).
- [decomp] Class `CDlgPwdHint` (vtable `0xe1f5e8`, xml `pwdhint.xml`, name string `0xe103a8`).
  Its command map (filled by the static initializer `0x43f9b0`): `IDCANCEL` and a second
  command (`0xdf69ac`, presumably `IDOK`) both go to `0x5a5b30`, the generic close.
  `0x7701d0` / `0x805f60` hide it when the login page or a relogin starts.
- The Daemon sends `command Win_PwdHint IDCANCEL` with each server-list "confirm" during login
  (`WineClient::clickChoose`). [hypothesis until the next live login with the popup]
