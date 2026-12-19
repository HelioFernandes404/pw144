# Market search ("Procurar nas lojas", TC144 busca)

The server's own dialog searches every open shop for an item, on the **Vendendo** (selling) or **Comprando** (buying) tab. The dialog is `CDlgTC144Busca` (`tc144_busca_janela.xml`), and the feature is server feature bit `0x4` (`globals.server_features`).

## Request (`0xa5ad30`)

The request is sent with `send_packet` (`0x93c220`):

- **Registers:** `ecx = 0x450`, `edx = buf`, and the length is pushed on the stack.
- **Body:** `{u8 1, u8 mode, u8 seq, u8 n, n × u32 tid}`.
  - `mode`: 1 = selling, 2 = buying.
  - `n`: at most 32 items.
- **Before sending:** the Client increments `market_seq`, clears `market_pending`, and the dialog sets `market_mode`.

## Reply (`0xa5ae90`)

- **Acceptance:** the Client keeps a reply only when its seq equals `market_seq`, `market_pending` is 0, and its mode equals `market_mode`.
- **Storage:** the results go into `std::vector` `market_results_begin`/`_end`, 0x24 bytes per entry. `market_state` becomes 2.

## Entry layout

| Offset | Field |
|---|---|
| 0x00 | owner role id |
| 0x04 / 0x08 / 0x0C | float x / y / z of the shop (world metres). The map shows (x/10 + 400, z/10 + 550). |
| 0x10 | item tid |
| 0x14 | unit price |
| 0x18 | units |
| 0x1C | `wchar_t*` shop name |
| 0x20 | u8 gray flag (shown greyed) |

## Live check (2026-12-18, account 2)

- **Selling side:** read after the user searched "Minério de Ferro" (tid 800) on Vendendo. Six shops; MATS E MAIS 1300 ×3, and others up to 6900. The prices are the same as the shop windows.
- **Buying side:** the Payload `market 2 800` sent the request itself. Six buyers came back, and `market_state` became 2. Best: "C/V> Mat 1/2", 1400 per unit, up to 50.

## Payload

`market <mode> <tid>...` sets `market_seq` + 1, `market_mode`, `market_pending = 0`, and `market_state = 0`. The state reaches 2 (or 5) only when this reply arrives, so the caller cannot read the previous search's results.

## Reply cap

A reply holds **at most 100 offers**, whatever the number of items asked. A 9-item search returned exactly 100, and the 32-item scan lost whole items. To get every offer, search one item at a time (or a few).

## Not used

`0x9eba90` / `0x9eac60` (globals `0x11132e0` / `0x11132f8`) is a different TC144 busca snapshot. It stayed empty during searches.
