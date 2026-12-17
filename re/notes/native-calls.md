# Native calls behind the Lua bindings (build 2457)

Found by disassembling the Lua bindings the Bridge used live (`re/ghidra/disasm.py`). These are
the calls the Payload makes on the Client's UI thread instead of going through Lua. All are
MSVC `thiscall` (this in `ecx`, callee pops) unless noted; strings are plain C strings (the
bindings pass the `AString`/`AWString` data pointer by value and destroy it themselves).

| Binding | Native sequence |
|---|---|
| `DlgApi.SetItemText(dlg, item, text)` (`0xb3b420`) | `m = get_aui_manager()` (`0x491bb0`, no args) → `d = m->vtbl[0x34](const char* dlg)` → `c = dialog_get_item(d, const char* item)` (`0xb16690`) → `c->vtbl[0x44](const wchar_t* text)` |
| `DlgApi.OnCommand(dlg, cmd)` (`0xb38e30`) | `d = m->vtbl[0x34](dlg)` → `m->vtbl[0x14](const char* cmd, d)` |
| `DlgApi.IsDialogShow(dlg)` (`0xb362e0`) | `d = m->vtbl[0x34](dlg)` → `bool d->vtbl[0x3c]()` |
| `PlayerAPI.Pickup(id, mode)` (`0x8501c0`) | `bool host_pickup(host, int id, int mode)` (`0x50ae70`); `host` = `[wrapper+4]` = `game->+0x1c->+0x28`. The binding then queues a 30 s "work" object for `HaveAction`; not needed by the Daemon. |
| `PlayerAPI.MoveTo(x, z, y)` (patched body `0x84e3ba`) | `auto_move_xyz` (`0x81aa10`): `ecx` = `&Vec3{x, y, z}`, `edx` = 0, push 0. Stack cleanup not proven: the Payload saves/restores `esp` around it. |

Calls must run on the Client's UI thread (the Payload subclasses the main window and runs
queued commands from its window procedure).

## Live validation (2026-12-17, second Client instance at the login screen, no login)

- Payload loaded through `WINEDLLOVERRIDES=version=n,b`, subclassed the window, `verifyBuild`
  passed (ready=1), no crash over several minutes.
- `IsShow` path exercised every 500 ms; `SetItemText("Win_Login", "DEFAULT_Txt_Account", …)`
  ran with no error; unknown item/dialog returned `no item` / `no dialog`.
- Not yet live: `host_pickup`, `auto_move_xyz` from the Payload, `OnCommand` (need a logged-in
  session; they are the same calls the Lua bindings make live today).
