# Challenge: CaptchaMina (anti-bot test on gathering)

Build 2457. Symbols in `re/symbols.toml` (`challenge_*`, `dlgapi_*`, `get_aui_manager`).

## What it is

Server-side anti-bot check on gathering. The server sends an image; the Client opens
`Win_TC144CaptchaMina` (`CDlgTC144CaptchaMina`, vtable `0xe7213c`, layout in
`reference/interfaces/tc144_captchamina_janela.xml`). The answer is typed on a virtual keyboard
(`Btn_Tecla00..35`, shuffled per image) into `DEFAULT_Edt_Resposta`. There is a deadline
(observed closing ~40-60 s after opening) and a retry limit. Unanswered: gathering blocked for a
while or the account is punished and disconnected (`TC144 captchamina: punished (type %d, %d min)`
in `EC.log`). Hiding the window does not avoid punishment (`C_SEM_JANELA` is reported).

## Signals

- `EC.log`: `TC144 captchamina: challenge N, image 256x64 (...) control ok 256x64 at (X,Y) shown 1`
  then `virtual keyboard on (36 keys, ...)`. Control (X,Y) is the image control; dialog origin is
  (X-32, Y-58), size 320x340.
- `DlgApi.IsDialogShow("Win_TC144CaptchaMina")` from the Bridge.

## Answering through Client functions (validated live, 34+ challenges on 16-17/12)

1. `DlgApi.SetItemText("Win_TC144CaptchaMina", "DEFAULT_Edt_Resposta", code)` (`0xb3b420`,
   calls control `vtbl[0x44]` = SetText on the `AUIEditBox`).
2. Next tick: `DlgApi.OnCommand("Win_TC144CaptchaMina", "confirmar")` (`0xb38e30`, calls
   `aui_manager.vtbl[0x14](cmd, dialog)`). The confirm handler (`0xa98960`) reads the edit box and
   sends it; it requires the dialog to have been open for >= 1500 ms.

Command table of the dialog (`0x45b860`): `confirmar` -> `0xa98960`, `tecla_*` -> `0xa990a0`
(appends a char through SetText), `apagar` -> `0xa991d0`, `trocar` -> `0xa99340`.

AUI access: `get_aui_manager` (`0x491bb0`) returns `game(0x10a7bcc)->+0x1c->+0x10->+0x8`;
`manager.vtbl[0x34]` = GetDialog; `dialog_get_item` (`0xb16690`, item name) = control;
`control.vtbl[0x40]` = GetText, `vtbl[0x44]` = SetText. DlgApi registration at `0xb488d0`.

## Reading the image

White-box path (2026-12-22, decomp/asm; live validation pending):

- `FUN_00a99630` (packet handler, `0xa99630`) decodes the S2C Challenge payload: 4-bit indices
  interpreted with a fixed 16-colour palette (dark-to-light `0xAARRGGBB`, e.g. `0xff181e24`),
  into a `width*height` u32 array.
- `FUN_00a97bd0` (`0xa97bd0`) creates the `A3DTexture` (vtable `0xe893c8`) with `width x height`
  and format `0x15` (`A8R8G8B8`), copies the rows, stores the wrapper at
  `CDlgTC144CaptchaMina + 0x2a8` (challenge number at `+0x2ac`) and releases the u32 array.
  Closing/swapping the dialog (`0xa97b00`) clears `+0x2a8`.
- `A3DTexture::LockRect` (`0xbd96f0`, thiscall, `RET 0x14`: `mip=0`, `void** pixels`,
  `int* pitch`, two padding args) returns the pixel buffer and row pitch;
  `A3DTexture::UnlockRect` (`0xbd9760`) releases it. Pixel dword is `0xAARRGGBB`.
- The Payload verb `captcha <path> <width> <height>` reads the dialog texture via LockRect,
  converts to RGB PPM `P6` and writes atomically. The Daemon waits for the PPM and passes
  `image_path` in `challenge.solve`; the solver converts it to PNG (`magick -resize 300%`) and
  asks the model. No screenshot, workspace or focus. The screenshot remains only as a fallback
  for the Bridge or when the PPM times out. Keyboard labels still come from `DlgApi.GetItemText`.

Not mapped: the source packet's 4-bit indices are transient (freed after the texture is filled).

## Pitfalls

- The Client sits on workspace 1 ("1 silent"): the solver must switch to that workspace and
  focus the window, then verify `activewindow` before `grim`. Focusing only the window from
  another workspace captured the wallpaper, and the models answered with an empty code (four
  punished challenges on 22/12).
- Opus refused most crops as a CAPTCHA; sonnet read every valid crop. The solver starts with
  sonnet and stays on sonnet for retries (an explicit --model opus falls back to sonnet).
- The Bridge must never restart a Route while the dialog is open (it used to clear the
  blocked state).
