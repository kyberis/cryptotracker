# Bluetooth proximity lock — design

Date: 2026-12-12. Status: approved in conversation ("si") on the design below.

## Intent

The owner wants the Crypto Wallet Leaf to show their portfolio only while a Bluetooth
"key" of theirs (a BLE keychain tag or their phone) is near, and to lock when the key goes
farther than about 10 m. Reading (owner's request + our stated reading, not contradicted):
**privacy** — someone who picks up the device, or looks at it while the owner is away from
the desk, must not see how much they hold.

## Goals

- The key is the owner's **iPhone** (answered: "iphone"). Pairing ("enrollment") is started
  from the web configurator and completed in the iPhone's Bluetooth settings.
- Lock the screen when the key is not seen, or its signal is below the configured
  threshold, for ~30 s in a row (debounce, so a single weak reading doesn't lock).
- Unlock by itself when the key is back in range with good signal (also debounced, shorter).
- While locked: amounts, balances, wallet values, allocation and addresses are hidden;
  a "Bloqueado" screen with a padlock is shown. Market prices/charts optionally visible.
- While locked, the USB configurator does not hand out config (addresses) or balances.
- Configurable from the configurator: on/off, distance (near / ~5 m / ~10 m, plus a
  "use current signal" calibration), show prices while locked yes/no, pair/forget key.

## Non-goals

- Real distance measurement. BLE gives signal strength (RSSI) only; "10 m" is a threshold
  that walls, pockets and bodies move a lot (in practice ~5–15 m). The UI says "~".
- A phone app. Nothing is installed on the phone.
- Cryptographic protection of the flash. Someone who reflashes the board can read NVS;
  the addresses are public anyway. This is a screen/USB privacy lock, not a vault.
- Bluetooth Classic (the ESP32-S3 has BLE only).

## Anti-goals (failure even if it "works")

- False locks while the owner sits at the desk with the key in a pocket (that would make
  the device annoying enough to be switched off). Debounce and an RSSI average matter more
  than fast locking.
- Getting locked out for good: if the key is lost there must be a way back.
- Breaking existing features: WiFi refresh cadence, alerts, flash, countdown, power-off.
- Flash amounts briefly at boot before the lock decides (boot must start locked when the
  lock is on, until the key is first seen).

## Constraints

- ESP32-S3 (T4-S3), Arduino-ESP32 2.0.17, PlatformIO, LVGL 8.4, 8 MB flash
  (`default_8MB.csv`, app partition must still fit), WiFi and BLE coexisting.
- Pure logic stays host-testable (`pio test -e native`), like `price_signal`.
- Configurator is English; device UI is Spanish.
- Never add private-key / seed fields (project rule).

## Approaches considered

1. **Passive scan for the key's advertisements (chosen).** The device scans continuously
   (passive, low duty) and matches the key:
   - tag: by its fixed (public / static random) address, chosen from a scan list in the
     configurator;
   - phone: phones rotate their BLE address (resolvable private address). The phone is
     bonded once (device advertises as connectable in a "pairing mode" started from the
     configurator, owner pairs it from the phone's Bluetooth settings), the device keeps the
     phone's identity resolving key (IRK) and then resolves its rotating addresses while
     scanning. No connection is kept open.
   Trade-off: works for tags with certainty; for phones it depends on the phone advertising
   often enough when idle (iPhones advertise frequently; Android varies) and, on iPhone, on
   the device showing up in iOS Settings at all (iOS lists mostly HID-type accessories).
2. **Keep a live connection to the phone and read the link RSSI.** Reliable signal while
   connected, but iOS/Android do not keep a generic BLE connection open without an app,
   and pretending to be a keyboard to keep it hides the iPhone on-screen keyboard. Rejected.
3. **A phone app.** Most reliable for phones, but a separate product to build and ship.
   Rejected (non-goal).

## Decided

- **Key = iPhone, identified by its IRK (approach 1, phone branch).** Enrollment, as done by
  the open-source ESPresense project: for ~2 min the device advertises as a BLE HID
  keyboard named "Crypto Leaf" so it appears in iOS Settings → Bluetooth; the owner taps it
  and accepts pairing; during bonding iOS hands over its identity resolving key (IRK); the
  device stores the IRK, stops advertising and drops the connection. The owner can then
  "Forget this device" on the iPhone (the IRK stays valid: it identifies the phone, not the
  bond), which avoids iOS treating it as a hardware keyboard. From then on the device scans
  passively and resolves the iPhone's rotating addresses with the IRK.
- Known iPhone limitation: a locked iPhone in a pocket advertises less often, so gaps of
  several seconds or more are normal. Lock debounce is therefore ~30 s on USB too (not 15 s),
  tuned on the hardware spike. If the spike shows gaps long enough to cause false locks with
  a reasonable debounce, report it before building the rest.
- Tag keys are out of scope for this iteration (no tag owned); the matcher keeps a "fixed
  address" path only if it costs nothing.

- One key at a time. Settings stored in `CwConfig` (JSON over serial like the rest):
  `lock_enabled` (bool, default false — nothing changes for existing users),
  `lock_rssi` (dBm threshold; presets near ≈ −60, ~5 m ≈ −75, ~10 m ≈ −85; default ~10 m),
  `lock_show_prices` (bool, default true), the key identity (type tag/phone, address, and
  for a phone its IRK — the IRK is a secret: write-only over serial like the WiFi password,
  never echoed by `get`).
- Lock decision is a pure state machine (host-tested): input = timestamped RSSI sightings
  (or none), output = locked/unlocked. Exponential/moving average of RSSI; lock after ~30 s
  without a sighting above threshold; unlock after ~3 s of sightings above threshold + a
  few dB hysteresis. Starts locked at boot when enabled.
- Locked UI (our call): one new full-screen locked view on top of everything, no swipe or
  tap navigation underneath: padlock, "Bloqueado — acercá tu llave". If `lock_show_prices`,
  that same view also lists the three market prices with their 24 h change (BTC/ETH/SOL are
  always listed, so it reveals nothing about holdings). No totals, balances, allocation,
  addresses, charts or detail views. Drop alerts are not shown while locked (they would
  reveal which coins are held); price flash is not shown either. The existing views are not
  redacted one by one.
- USB while locked (our call): `get`, `set`, `refresh`, `test_alert` and anything carrying
  addresses or balances return `{"ok":false,"error":"locked"}`. `hello` works, and `status`
  returns a cut-down reply (wifi, power, `lock`, `key_rssi`, no amounts/addresses/assets) so
  the configurator can show "Locked — key signal −92 dBm, bring it closer".
- Lost key: `factory_reset` (already exists, wipes config incl. wallets) stays allowed when
  locked; holding BOOT for power-off stays allowed. No other bypass.
- Configurator: a "Bluetooth lock" section: enable, distance select, "Calibrate: use the
  current signal of my key", show-prices checkbox, "Pair my iPhone" (device enters
  enrollment for ~2 min; configurator shows the iOS steps and confirms when the IRK arrived), "Forget key",
  and a live "key signal: −68 dBm (near)" readout in Device status.
- `status` gains `lock` (`off`/`locked`/`unlocked`) and `key_rssi`.

- Battery (our call): the scan keeps running on battery at a lower duty cycle; the lock
  debounce is longer on battery (~60 s) to avoid false locks. The spike measures the
  current draw; if it is large, report it.

## Left to the builder

- BLE stack choice (NimBLE-Arduino is the expected one: smaller and supports bonding/IRK
  resolution), scan window/interval, and how BLE and WiFi share the radio without hurting
  the 10 s price cadence.
- Exact RSSI presets and averaging constants, within the behaviour above.
- The first task is a hardware spike: enroll the owner's iPhone, then log how often it is
  seen and at what RSSI (on the desk, in a pocket, screen locked, at ~5 and ~10 m), and the
  extra current draw. Its numbers set the presets and debounce.
- Exact serial command names for scan/pair/forget/calibrate.
