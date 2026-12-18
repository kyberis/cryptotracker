# Crypto Wallet Leaf

Firmware for the **LilyGO T4-S3** (ESP32-S3, 2.41" RM690B0 AMOLED, 600×450) that tracks your
**BTC, ETH and SOL** wallets: total value, value per asset, allocation and price charts. It reads
the **on-chain balances of your public addresses** (every 5 minutes by default), including ETH and
SOL staking, and shows them in the currency you choose. You configure it from a **local web app
over USB**.

| Home | Detail | Allocation | Market |
|---|---|---|---|
| ![](screenshots/1-inicio.png) | ![](screenshots/2-detalle-btc.png) | ![](screenshots/3-distribucion.png) | ![](screenshots/3b-mercado.png) |

The screenshots come from the real UI (`src/ui.cpp`) rendered with LVGL 8.4 on the host
(`test/render/`), using real Binance prices and sample balances.

## Features

- **Balances read on-chain** from public addresses only (never private keys or seed phrases).
  Up to 4 addresses per coin, summed, each with an optional label.
- **Staking**
  - ETH, added automatically: liquid-staking tokens held at your ETH addresses (stETH, wstETH,
    rETH, cbETH, converted at each token's on-chain rate) and **Everstake pooled staking**, which is
    what Trezor Suite's "Stake ETH" uses.
  - SOL: add your **stake account** address as another SOL wallet (see [Staking](#staking)).
- **Display currency:** USD, EUR, GBP, ARS, BRL, MXN or COP (Binance FX rates). Large amounts are
  shown compactly (`ARS 103M`). A **second currency** (EUR by default, or off) shows the total
  again in smaller type next to it.
- **Charts:** 1H / 12H / 24H / 7D / 30D, with price references on the Y axis.
- **Price-drop alert:** full-screen pulsing red alert when a coin you hold falls a chosen
  percentage below its high of the last 6 h (window configurable: 1–24 h).
- **Price-rise alert:** the same, in green, when a coin you hold rises a chosen percentage above
  its low of the same window.
- **Bluetooth lock:** pair once from the configurator (*Pair my iPhone*, then Settings →
  Bluetooth → *Crypto Leaf* → Pair on the iPhone; afterwards you can "Forget This Device" there).
  The device then recognises the iPhone's rotating Bluetooth address with the key it received and
  only listens; it never stays connected. With the lock on, a padlock screen hides every amount,
  balance, chart and address (optionally listing market prices) when the iPhone hasn't been near
  for ~30 s (~60 s on battery), and it lifts within a few seconds of the iPhone coming back. It
  starts locked at boot. Bluetooth measures signal, not distance: walls and pockets move the
  "~10 m" a lot. Turning Bluetooth off from the iPhone's Control Center doesn't stop it
  advertising (no lock); turning it off in Settings does. While locked the configurator can't read
  or change anything; lost iPhone → *Factory reset* (also forgets the iPhone).
- **Price flash:** once a minute the coin's card briefly tints: green when it rose, orange
  when it fell, red when it fell 0.5 % or more in that minute (configurable, can be turned off).
- **Instant boot:** a splash screen, then amounts right away from the last balances and prices
  saved in flash; charts fill in when they arrive.
- **Bluetooth lock (optional):** the portfolio shows only while your paired iPhone is near; it
  locks ~30 s after the iPhone leaves (~10 m, approximate) and unlocks by itself when it is back.
- **Power-aware refresh:** prices every 10 s while on USB power, everything every 5 min on
  battery (both configurable); plugging in or unplugging switches within ~2 s.
- **Power off:** hold BOOT ~3 s for deep sleep; press BOOT to wake.
- **Configurator** (English) with WiFi scan and connection test, address validation with a live
  balance check, live device status, test alert, reboot, power off and factory reset.

## Quick facts

| Item | Value |
|---|---|
| Hardware | LilyGO T4-S3 (ESP32-S3, 8 MB PSRAM, 8 or 16 MB flash, USB-Serial/JTAG on USB-C) |
| Framework | Arduino-ESP32 2.0.17 (`espressif32@6.9.0`), PlatformIO |
| UI library | LVGL 8.4 via LilyGo-AMOLED-Series **v1.2.4** (pinned) |
| JSON | ArduinoJson 7 |
| Firmware version | `CW_FW_VERSION` in `platformio.ini` (currently `1.0.0`) |
| Build envs | `t4-s3` (device), `native` (host unit tests) |
| Storage | NVS: config (JSON), last balances, last prices and FX rate |
| Config transport | Newline-delimited JSON over USB serial, 115200 baud |
| Max wallets | 4 per asset (`CW_MAX_WALLETS`) |
| Assets | BTC, ETH (+ liquid staking, Everstake), SOL (+ stake accounts) |
| On-screen language | Spanish (the configurator is in English) |

## How it works

```
 Configurator (Chrome/Edge)  ──USB──▶  T4-S3
   WiFi + public addresses              ├─ core 1: LVGL UI, serial protocol, BOOT button, alerts
                                        └─ core 0: network task
                                             ├─ balances every 5 min (configurable; on battery ≥ battery interval)
                                             │    BTC → mempool.space (Esplora API)
                                             │    ETH → ethereum-rpc.publicnode.com
                                             │          one JSON-RPC batch per address:
                                             │          balance + LST balances/rates + Everstake
                                             │    SOL → solana-rpc.publicnode.com
                                             ├─ prices + FX rate every 10 s on USB / 5 min on battery (Binance)
                                             ├─ 1H chart with each price round, other charts every 15 min
                                             └─ last balances/prices saved to flash
```

- HTTPS is verified against a fixed set of root CAs (`src/root_cas.h`).
- The BTC API, ETH RPC and SOL RPC endpoints can be changed under *Advanced* in the configurator.
- Prices are in USDT (≈ USD) and converted to the display currency with a Binance FX pair. Until
  the rate is known, amounts stay in USD rather than showing a wrong number.

### Staking

| Where your stake is | Supported | How |
|---|---|---|
| ETH liquid staking token (stETH, wstETH, rETH, cbETH) at your address | Yes, automatic | `balanceOf` + the token's exchange rate |
| ETH staked from Trezor Suite (Everstake pool) | Yes, automatic | Everstake Accounting contract `0x7a7f0b3c23C23a31cFcb0c44709be70d4D545c6e`: autocompound + pending + pending-deposited + unclaimed withdraw request |
| SOL stake account (including Trezor / Everstake) | Yes, manual | Add the **stake account address** as a SOL wallet (label it "Staking"). Find it in Trezor Suite or on Solscan (`solscan.io/account/<your address>#stakeAccounts`). |
| Solo validator, exchange staking, other LSTs | No | — |

Finding SOL stake accounts automatically needs `getProgramAccounts`, which free public RPCs
block without an API token.

### Limitations

- No other ERC-20 / SPL tokens.
- No xpub / extended keys. Hardware wallets such as Trezor spread a BTC account over many
  addresses; add the ones that hold funds (up to 4), or the total won't match the wallet app.
- WiFi must be 2.4 GHz (ESP32-S3 limitation).
- The on-screen fonts are ASCII-only, so currencies show as `$`, `R$` or the ISO code (`EUR 54,468`).

## 1. Flash the firmware

Requires [PlatformIO](https://platformio.org/).

```bash
git clone https://github.com/kyberis/cryptotracker.git && cd cryptotracker
pio run -e t4-s3 -t upload
pio device monitor        # optional: view logs
```

With no WiFi and no wallets configured, the device shows a "Configura el dispositivo"
(configure the device) screen.

### Troubleshooting the upload

- **"No serial data received" / board not detected:** put the board into download mode by hand.
  Hold **BOOT**, press and release **RST**, then release BOOT. If you can't find RST, unplug USB,
  hold BOOT, plug USB back in, then release BOOT. The screen goes dark or freezes in download mode.
- **"Resource busy" / port in use:** close the configurator tab (or every Chrome tab that is
  connected to the device). Only one program can open the serial port at a time.
- **After flashing, the screen stays black:** press **RST** once. After entering download mode by
  hand, the board sometimes doesn't reset itself after the upload.
- **Flash size:** `platformio.ini` uses an 8 MB layout (`default_8MB.csv`). Units with 16 MB of
  flash work too; the upper half just goes unused.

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

You can also open `configurator/index.html` directly. It needs a browser with **Web Serial**:
desktop Chrome, Edge, Brave or Opera. Keep only **one** configurator tab connected.

1. Click **Connect via USB** and choose the ESP32-S3 port ("USB JTAG/serial debug unit").
2. **WiFi:** click *Scan* to list 2.4 GHz networks and enter the password. *Test connection*
   makes the device try the network without saving it, and reports the IP and signal, or why it
   failed (network not found, wrong password, timeout).
3. **Wallets:** paste your BTC (`bc1…`, `1…`, `3…`), ETH (`0x…`) and SOL addresses, and SOL stake
   accounts. *Check* validates the checksum and fetches the current balance from your browser.
4. **Preferences**

   | Setting | Options |
   |---|---|
   | Prices when plugged in (USB) | 10 s (default, as often as possible), 15 s, 30 s, 1, 2 or 5 min |
   | On battery (prices and balances) | every 1, 2, 5 (default), 10, 15, 30 or 60 min |
   | Read balances (on USB) every | 1–60 min (default 5) |
   | Orientation | landscape / portrait, USB-C on either side (reboots) |
   | Time zone | for the clock |
   | Price currency | USD, EUR, GBP, ARS, BRL, MXN, COP |
   | Second currency | off, or one of the same list (default EUR); total shown small next to the main one |
   | Price-drop alert | off, −3 %, −5 % (default), −10 %, −15 % below the window high |
   | Price-rise alert | off, +3 %, +5 % (default), +10 %, +15 % above the window low |
   | Alert window | last 1, 2, 4, 6 (default), 12 or 24 h (both alerts) |
   | Flash on price updates | on (default) / off |
   | Red flash when the price drops within a minute | −0.3 %, −0.5 % (default), −1 %, −2 % |
   | Font size | small, normal, large (reboots) |
   | Brightness | 8–255 |
   | Bluetooth lock | pair/forget your iPhone, on/off (default off), lock beyond very near / ~5 m / ~10 m (default) or *Use current signal*, show market prices while locked |
   | Advanced | data server URLs, HTTPS certificate verification |

5. Click **Save to device**.

The **Device status** panel shows WiFi, total value, per-wallet balances, the last fetch and a
countdown to the next one. Its buttons: *Read balances now*, *Reboot*, *Test alert*, *Power off*
and *Factory reset*.

## Using the device

- Tap the left or right half of the screen to go to the previous or next page (**Home**, **Detail**,
  **Allocation**, **Market**, wrapping around). There is no swiping.
- **Market** is a quick view of how the coins are doing: each one's price, 24h change, 24h low–high
  and a 24h sparkline (green if up over the day, red if down).
- Tap an asset card to open its detail view. The detail view shows the coin's price large and your
  position (value, amount, share) smaller beside it; switch BTC/ETH/SOL at the top.
  ETH shows how much of the balance is staked.
- 1H / 12H / 24H / 7D / 30D change the chart range (24H by default). The home and detail views each
  remember the last range you picked, also after a reboot or power off.
- Long-press the total value to force a balance refresh.
- **Power:** hold **BOOT** ~3 s to turn it off (deep sleep: screen and WiFi off). Press **BOOT** to
  turn it back on. *Power off* in the configurator does the same.
- **Screen on battery:** the screen turns off 15 s after the last touch or button press (configurable,
  or *Always on*). Press **BOOT** to turn it on; **RST** also works but reboots the device. Touching
  the dark screen does nothing, so it doesn't wake in a pocket. Plugging or unplugging USB and a
  price-drop alert also turn it on. Prices and balances keep updating while it's off. On USB it stays on.
- **Price-drop alert:** the screen pulses red for ~8 s (tap to dismiss) when a coin you hold
  falls the chosen percentage below its highest price of the alert window (last 6 h by default,
  from Binance's rolling-window ticker). It fires again at each further multiple (−5 %, −10 %, …)
  and re-arms once the coin is back above −(N−1) % (−4 % for a 5 % threshold); saving other
  settings doesn't re-trigger it. It never fires on prices restored from flash at boot.
- **Price-rise alert:** the same screen in green ("SUBA DE PRECIO") when a coin you hold rises the
  chosen percentage above its lowest price of the alert window; again at +2N %, +3N %…, re-arms
  under +(N−1) %. If a drop and a rise fire in the same update (different coins), the drop is shown.
- **Price flash:** about once a minute (and on every update on battery) each coin's card tints
  for ~1.4 s, and the price on the detail view: green if it rose, orange if it fell, red if it fell
  by the red-flash threshold or more, compared with the price about a minute earlier. Fast USB
  refreshes in between don't flash. No flash on the first update after boot.
- The footer shows how long ago balances were read and when the next read happens.
- Next to "Valor total", the dashboard counts down to the next price update (10 s on USB, 5 min on battery by default) and the
  next balance read (`Precio 0:42   Saldos 2:52`).

## Serial protocol (for the configurator or scripts)

Requests are one JSON object per line (`\n`-terminated) with a `cmd` field and an optional `id`.
Responses are one line: `@CW ` followed by JSON that echoes `id` and `cmd` and includes `ok` (bool),
plus `error` (string) when `ok` is false. Lines that don't start with `@CW ` are logs.

| `cmd` | Purpose | Notable response fields |
|---|---|---|
| `hello` | Identify the device | `device` (`"crypto-wallet-leaf"`), `fw`, `mac`, `max_wallets` |
| `get` | Read the config (secrets omitted) | `config` |
| `set` | Apply and persist the config (`config` object in the request) | `reboot` (true if rotation or font size changed) |
| `status` | Live state | `wifi` (`no_config`/`connecting`/`online`/`offline`), `ip`, `rssi`, `balances_age_s`, `prices_age_s`, `next_balances_s`, `next_prices_s`, `power` (`usb`/`battery`), `total_usd`, `currency`, `fx` (display currency per USD, 0 = not known yet), `currency2`, `fx2`, `lock` (`off`/`locked`/`unlocked`), `key_rssi` (averaged iPhone signal, 0 = not seen), `key_paired`, `dma_free`, `dma_block`, `dma_block_min` (internal DMA-capable RAM: free, largest block now, smallest largest-block seen), `assets.{btc,eth,sol}.{price,balance,value_usd,wallets[]}`. While locked only `wifi`, `ip`, `rssi`, `power`, `lock`, `key_rssi`, `key_paired` |
| `refresh` | Force a balance fetch | — |
| `scan` | List WiFi networks | `networks[]` (`ssid`, `rssi`, `secure`) |
| `wifi_test` | Try `ssid`/`password` without saving (omit `password` to test the stored one for the same SSID), then reconnect to the stored network. Replies when done (≤ ~60 s) | `connected`, then `ip`, `rssi`, `internet` (DNS OK) or `reason` (`no_ap`/`auth`/`timeout`) |
| `test_alert` | Show the price-drop alert with sample values (the coin you hold most of, at the configured threshold and window); `{"rise":true}` shows the green rise alert | — |
| `power_off` | Deep sleep (screen and WiFi off); press BOOT to wake | — |
| `ui_bench` | Smoothness test on the real panel (~3 s, wakes the screen) | `bench.full_avg_ms`, `full_max_ms` (whole-screen redraw), `page_ms[4]` (turning to each page), `alert_fps`, `alert_frame_max_ms`, `alert_close_ms` |
| `reboot` | Restart the device | — |
| `factory_reset` | Wipe the config and forget the paired iPhone | — |
| `key_enroll` | Open iPhone pairing for 120 s | — |
| `key_status` | Pairing state | `paired`, `enroll` (`idle`/`waiting`/`done`/`failed`), `last_rssi`, `last_age_ms`, `scanning`, `adv_seen`, `rpa_seen` |
| `key_forget` | Forget the iPhone (turns the lock off) | — |
| `key_log` | `{"on":true}` prints `[KEY] rssi=` for each iPhone sighting | — |

While the lock is engaged every command except `hello`, `status`, `key_status`, `reboot`,
`power_off` and `factory_reset` answers `{"ok":false,"error":"locked"}`.

Config JSON (`config_to_json` / `config_apply_json`, struct `CwConfig` in `src/config_model.h`):

| Field | Type / range |
|---|---|
| `wifi.ssid`, `wifi.password` | strings (password write-only; `get` returns `has_password`) |
| `wallets.{btc,eth,sol}[]` | `{address, label}`, up to 4 each |
| `balance_interval_min` | 1–60: balances on USB power (default 5) |
| `price_interval_s` | 10–600: prices on USB power (default 10) |
| `battery_interval_min` | 1–60: on battery, prices every N min and balances every max(N, `balance_interval_min`) (default 5) |
| `battery_screen_s` | 0 or 5–600: on battery, screen off N s after the last touch or button press; 0 = always on (default 15) |
| `brightness` | 8–255 |
| `rotation` | 0–3 |
| `font_size` | 0–2 |
| `currency` | `USD` `EUR` `GBP` `ARS` `BRL` `MXN` `COP` |
| `currency2` | same codes, or `""` = off (default `EUR`) |
| `alert_drop_pct` | 0–50 (0 = off): % below the high of the alert window |
| `alert_rise_pct` | 0–50 (0 = off): % above the low of the alert window (default 5) |
| `alert_window_h` | 1, 2, 4, 6, 12 or 24 (default 6), shared by both alerts |
| `flash_enabled` | bool (default true) |
| `flash_red_pct` | 0.1–10 (default 0.5) |
| `lock_enabled` | bool (default false; refused until an iPhone is paired) |
| `lock_rssi` | −100…−60 dBm (default −85 ≈ 10 m) |
| `lock_show_prices` | bool (default true) |
| `tz` | POSIX TZ string |
| `tls_verify` | bool |
| `endpoints.{btc,eth,sol}` | `https://` URLs |

An invalid field rejects the whole `set` and leaves the stored config unchanged. Stored configs
that still use the old Solana RPC (`api.mainnet-beta.solana.com`) are migrated to the new default.

## Repository layout

```
src/
  main.cpp          boot, UI loop, splash, price flash + price-drop alerts, BOOT button / power off, battery
  net.cpp           network task: WiFi, balances (incl. staking), prices, FX, charts, persistence
  parse.cpp         API response parsers, currencies, number formatting (pure, host-tested)
  config_model.cpp  config struct + JSON protocol format (pure, host-tested)
  price_signal.cpp  price-move classification (flash) and drop-from-window-high alert levels (pure, host-tested)
  ble_rpa.cpp       AES-128 + Bluetooth address resolution with the iPhone's IRK (pure, host-tested)
  lock_model.cpp    debounced proximity-lock state machine (pure, host-tested)
  ble_key.cpp       NimBLE: iPhone enrollment (IRK) and passive scan
  state.cpp         shared runtime state helpers (totals, values)
  storage.cpp       NVS persistence of the config
  serial_cmd.cpp    USB serial protocol with the configurator
  ui.cpp            LVGL 8 UI (no Arduino dependencies)
  root_cas.h        pinned TLS root certificates (generated)
configurator/       local web app (index.html + start.mjs, no dependencies)
scripts/
  gen_root_cas.py   regenerates src/root_cas.h
test/
  test_parse/       Unity tests for parse.cpp
  test_config/      Unity tests for config_model.cpp
  test_signal/      Unity tests for price_signal.cpp
  test_rpa/         Unity tests for ble_rpa.cpp (FIPS-197 and Bluetooth spec vectors)
  test_lock/        Unity tests for lock_model.cpp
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

The render harness accepts `CW_FONT=0..2` (font size) and `CW_CUR=EUR:0.93` (currency and rate),
and has extra scenes: `splash`, `alert`, `flash`, `setup`, `loading`.

### Notes for contributors and AI agents

- Keep `parse.cpp`, `config_model.cpp`, `price_signal.cpp`, `ble_rpa.cpp` and `lock_model.cpp` free of Arduino dependencies. The
  `native` test env compiles only these files (`build_src_filter` in `platformio.ini`).
- `ui.cpp` must not depend on Arduino either, so the host render harness can build it.
- Keep large structs (`PortfolioState`, `CwConfig`) off the task stacks: `PortfolioState` holds every
  chart series. A stack overflow on `set` was fixed this way; the loop task stack is 16 KB.
- ArduinoJson 7's `serializeJson(doc, String&)` **replaces** the string, it doesn't append.
- Don't upgrade LilyGo-AMOLED-Series past **v1.2.4**: newer versions (`master`) moved to
  LVGL 9, and this UI is written for LVGL 8.4.
- Changes to the config schema must update `CwConfig`, `config_to_json`, `config_apply_json`,
  the `test_config` tests and `configurator/index.html` together.
- Never add fields for private keys or seed phrases. The device only handles public addresses.

## Donate

This project is **free**: no paid plans, no subscriptions, no paywalled features. The only way to support it is a voluntary donation. If it's useful to you, you can donate in crypto:

| Network | Address |
|---|---|
| Bitcoin (BTC) | `bc1qxgn962xn2lmpuj7fva3p2xch076xceg3zkeaqg` |
| Ethereum (ETH) | `0xb3992DC41E971311C504800c648b6ECF20C2aD8A` |
| Solana (SOL) | `4xwvG5AGm1EESzfjMLPbgA5cdPrvi6KgWZX7p2Rp65Nu` |

Send each coin only on its own network, and double-check the address before sending. Donations are voluntary and don't unlock anything; they help keep the software going.
