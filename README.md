# Crypto Wallet Leaf

Firmware for the **LilyGO T4-S3** (ESP32-S3, 2.41" RM690B0 AMOLED, 600×450) that shows the
USD value of your **BTC, ETH and SOL** wallets: total value, value per asset, allocation, and
price charts (1H / 12H / 24H / 7D / 30D). It reads the **on-chain balances of your public addresses
every 5 minutes** (configurable). You configure it from a **local web app over USB**.

| Home | Detail | Allocation |
|---|---|---|
| ![](screenshots/1-inicio.png) | ![](screenshots/2-detalle-btc.png) | ![](screenshots/3-distribucion.png) |

The screenshots come from the real UI (`src/ui.cpp`) rendered with LVGL 8.4 on the host
(`test/render/`), using real Binance prices and sample balances.

## Quick facts

| Item | Value |
|---|---|
| Hardware | LilyGO T4-S3 (ESP32-S3, 8 MB PSRAM, USB-Serial/JTAG on USB-C) |
| Framework | Arduino-ESP32 2.0.17 (`espressif32@6.9.0`), PlatformIO |
| UI library | LVGL 8.4 via LilyGo-AMOLED-Series **v1.2.4** (pinned) |
| JSON | ArduinoJson 7 |
| Firmware version macro | `CW_FW_VERSION` in `platformio.ini` (currently `1.0.0`) |
| Build envs | `t4-s3` (device), `native` (host unit tests) |
| Config storage | NVS (ESP32 flash) |
| Config transport | Newline-delimited JSON over USB serial, 115200 baud |
| Max wallets | 4 per asset (`CW_MAX_WALLETS`), balances are summed |
| Supported assets | Native BTC, ETH, SOL only |

## How it works

```
 Configurator (Chrome/Edge)  ──USB──▶  T4-S3
   WiFi + public addresses              ├─ core 1: LVGL UI + serial protocol
                                        └─ core 0: network task
                                             ├─ on-chain balances every 5 min
                                             │    BTC → mempool.space (Esplora API)
                                             │    ETH → ethereum-rpc.publicnode.com (JSON-RPC)
                                             │    SOL → solana-rpc.publicnode.com (JSON-RPC)
                                             ├─ prices every 60 s  (Binance)
                                             └─ charts every 15 min (Binance klines)
```

- **Public addresses only.** The device never asks for private keys or seed phrases.
- Up to 4 addresses per coin, summed. Each can have an optional label ("Ledger", "Phantom", …).
- The last known balances are saved to flash and shown at boot, before the first fetch.
- HTTPS is verified against a fixed set of root CAs (`src/root_cas.h`).
- The BTC API, ETH RPC and SOL RPC endpoints can be changed in the config.

**Limitations**
- Native coins only, plus ETH **liquid staking** tokens held at your ETH addresses (stETH, wstETH, rETH, cbETH),
  counted as ETH at each token's on-chain exchange rate, and **Everstake pooled staking** (what Trezor Suite's "Stake ETH"
  uses; read from Everstake's Accounting contract `0x7a7f…5c6e`). No other ERC-20 / SPL tokens, no solo-validator or exchange staking.
- xpub / extended keys are not supported. Add individual addresses instead.
- WiFi must be 2.4 GHz (ESP32-S3 limitation).

## 1. Flash the firmware

Requires [PlatformIO](https://platformio.org/).

```bash
git clone https://github.com/kyberis/cryptotracker.git && cd cryptotracker
pio run -e t4-s3 -t upload
pio device monitor        # optional: view logs
```

With no WiFi and no wallets configured, the device shows a "Configura el dispositivo" (configure the device) screen. Note: the device's on-screen UI is in Spanish; the configurator is in English.

### Troubleshooting the upload

- **"No serial data received" / board not detected:** put the board into download mode by hand.
  Hold **BOOT**, press and release **RST**, then release BOOT. Both buttons are on the edge of
  the board next to the USB-C port. If you can't find RST, unplug USB, hold BOOT, plug USB back
  in, then release BOOT. The screen goes dark or freezes while in download mode.
- **After flashing, the screen stays black:** press **RST** once. When you enter download mode by
  hand, the board sometimes doesn't reset itself after the upload.
- **Flash size:** `platformio.ini` uses an 8 MB layout (`default_8MB.csv`). Some units have
  16 MB of flash. The 8 MB layout still works on those boards, but the upper half goes unused.

### Back up / restore the existing flash (optional)

Run these in download mode. Set the size to your chip's flash size (`esptool.py flash_id` reports it).

```bash
ESPTOOL=~/.platformio/packages/tool-esptoolpy/esptool.py
PORT=/dev/cu.usbmodemXXXX

# backup (16 MB example)
python3 $ESPTOOL --chip esp32s3 --port $PORT --before no_reset --after no_reset \
  -b 921600 read_flash 0 0x1000000 backups/backup.bin

# restore
python3 $ESPTOOL --chip esp32s3 --port $PORT write_flash 0 backups/backup.bin
```

`backups/` is git-ignored because a dump contains the saved WiFi password.

## 2. Configure with the local app

```bash
cd configurator
node start.mjs            # opens http://localhost:5177
```

You can also open `configurator/index.html` directly in Chrome.

1. Click **Connect via USB** and choose the ESP32-S3 port.
2. **WiFi:** click *Scan* to list 2.4 GHz networks, enter the password, and optionally *Test connection*
   (the device tries the network without saving it and reports IP/signal or why it failed).
3. **Wallets:** paste your BTC (`bc1…`, `1…`, `3…`), ETH (`0x…`) and SOL addresses.
   *Check* validates the checksum and fetches the current balance from your browser.
4. **Preferences:** set the refresh interval (default 5 min), rotation, time zone, brightness, display currency
   (USD, EUR, GBP, ARS, BRL, MXN, COP — converted with Binance FX pairs; on-screen as `$`, `R$` or the ISO code
   because the display fonts are ASCII-only) font size (small / normal / large; changing it or the rotation reboots the device) and the **price-drop alert**:
   a pulsing full-screen red alert for ~8 s (tap to dismiss) when a coin you hold falls by the chosen % in 24 h
   (off / 3 / 5 (default) / 10 / 15 %; fires again at each further multiple, re-arms after recovering).
5. Click **Save to device**. The status panel shows WiFi, per-wallet balances, the time of
   the last fetch, and a countdown to the next one.

The configurator needs a browser with **Web Serial** support: desktop Chrome, Edge, Brave or Opera.

## Using the device

- Swipe ← → between **Home**, **Detail** and **Allocation**.
- Tap an asset card to open its detail view. On the detail view, switch BTC/ETH/SOL at the top.
- 1H / 12H / 24H / 7D / 30D change the chart range.
- Long-press the total value to force a balance refresh.
- **Power:** hold **BOOT** ~3 s (or *Power off* in the configurator) to turn it off (deep sleep: screen and WiFi off);
  press **BOOT** to turn it back on.
- The footer shows how long ago balances were read and when the next read happens.

## Serial protocol (for the configurator or scripts)

Requests and responses are one JSON object per line (`\n`-terminated). Each request has a `cmd`
field. An optional `id` is echoed back in the response. Every response includes `ok` (bool), plus
`error` (string) when `ok` is false.

| `cmd` | Purpose | Notable response fields |
|---|---|---|
| `hello` | Identify the device | `device` (`"crypto-wallet-leaf"`), `fw`, `mac`, `max_wallets` |
| `get` | Read the config (secrets omitted) | `config` |
| `set` | Apply and persist the config (`config` object in the request) | `reboot` |
| `status` | Live state | `wifi` (`no_config`/`connecting`/`online`/`offline`), `ip`, `rssi`, `balances_age_s`, `prices_age_s`, `next_balances_s`, `total_usd`, `currency`, `fx` (display currency per USD, 0 = not known yet), `assets.{btc,eth,sol}.{price,balance,value_usd,wallets[]}` |
| `refresh` | Force a balance fetch | — |
| `scan` | List WiFi networks | — |
| `wifi_test` | Try `ssid`/`password` without saving (omit `password` to test the stored one for the same SSID), then reconnect to the stored network. Replies when done (≤ ~60 s) | `connected`, `ip`, `rssi`, `internet` (DNS OK), or `reason` (`no_ap`/`auth`/`timeout`) |
| `power_off` | Deep sleep (screen and WiFi off); press BOOT to wake | — |
| `test_alert` | Show the price-drop alert with sample values (coin you hold most of, at the configured threshold) | — |
| `reboot` | Restart the device | — |
| `factory_reset` | Wipe the config | — |

Config fields (`CwConfig` in `src/config_model.h`): `wifi_ssid`, `wifi_pass`, `wallets` (per
asset: `address`, `label`), `balance_interval_min`, `brightness` (8–255), `rotation` (0–3), `font_size` (0–2), `alert_drop_pct` (0–50, 0 = off), `currency` (`USD`/`EUR`/`GBP`/`ARS`/`BRL`/`MXN`/`COP`),
`tz` (POSIX TZ string), `tls_verify`, `btc_api`, `eth_rpc`, `sol_rpc`. The JSON
serialization lives in `config_to_json` / `config_apply_json`.

## Repository layout

```
src/
  main.cpp          boot, UI loop, brightness, battery, burn-in protection
  net.cpp           network task: WiFi, balances, prices, charts
  parse.cpp         API response parsers and number formatting (pure, host-tested)
  config_model.cpp  config struct + JSON protocol format (pure, host-tested)
  state.cpp         shared runtime state (prices, balances, charts)
  storage.cpp       NVS persistence
  serial_cmd.cpp    USB serial protocol with the configurator
  ui.cpp            LVGL 8 UI (no Arduino dependencies)
  root_cas.h        pinned TLS root certificates (generated)
configurator/       local web app (index.html + start.mjs, no dependencies)
scripts/
  gen_root_cas.py   regenerates src/root_cas.h
test/
  test_parse/       Unity tests for parse.cpp
  test_config/      Unity tests for config_model.cpp
  render/           host harness that renders the UI to PNG screenshots
screenshots/        generated UI screenshots
```

## Development

| Task | Command |
|---|---|
| Build | `pio run -e t4-s3` |
| Build + upload | `pio run -e t4-s3 -t upload` |
| Serial monitor | `pio device monitor` |
| Unit tests (host) | `pio test -e native` |
| Screenshots | `LVGL=<lvgl v8.4.0> ARDUINOJSON=<ArduinoJson/src> test/render/build.sh && test/render/shoot.sh` |
| Regenerate TLS roots | `pip install certifi && python3 scripts/gen_root_cas.py` |

### Notes for contributors and AI agents

- Keep `parse.cpp` and `config_model.cpp` free of Arduino dependencies. The `native` test env
  compiles only these two files (`build_src_filter` in `platformio.ini`).
- `ui.cpp` must not depend on Arduino either, so the host render harness can build it.
- Don't upgrade LilyGo-AMOLED-Series past **v1.2.4**: newer versions (`master`) moved to
  LVGL 9, and this UI is written for LVGL 8.4.
- Changes to the config schema must update `CwConfig`, `config_to_json`, `config_apply_json`,
  the `test_config` tests, and `configurator/index.html` together.
- Never add fields for private keys or seed phrases. The device only handles public addresses.
