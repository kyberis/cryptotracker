# Bluetooth Proximity Lock Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The device shows the portfolio only while the owner's iPhone is near (BLE, ~10 m RSSI threshold) and shows a lock screen otherwise.

**Architecture:** A pure, host-tested core (`src/ble_rpa.*`: AES-128 + Bluetooth `ah()` to resolve the iPhone's rotating addresses with its IRK; `src/lock_model.*`: debounced lock state machine). A device module (`src/ble_key.*`, NimBLE) enrolls the iPhone once as a HID "keyboard" to obtain its IRK, then scans passively and feeds sightings to the state machine. `main.cpp` drives a new full-screen lock view in `ui.cpp` and gates `serial_cmd.cpp`.

**Tech Stack:** ESP32-S3 / Arduino-ESP32 2.0.17, PlatformIO, NimBLE-Arduino 1.4.x, LVGL 8.4, ArduinoJson 7, Unity (native tests).

**Spec:** `docs/superpowers/specs/2026-12-12-bluetooth-proximity-lock-design.md`

## Global Constraints

- Lock is **off by default** (`lock_enabled=false`); existing users see no change.
- Key = the owner's iPhone, identified by its IRK obtained through HID-style enrollment (~2 min window, device name "Crypto Leaf"). No phone app. Tags out of scope.
- Lock after ~30 s without a good sighting on USB, ~60 s on battery; unlock by itself when the key is back (debounced, shorter). Starts locked at boot when enabled.
- RSSI presets: near ≈ −60, ~5 m ≈ −75, ~10 m ≈ −85 (default); UI always says "~".
- Locked screen: padlock + "Bloqueado — acercá tu llave"; with `lock_show_prices` also the 3 market prices and 24 h change. No totals, balances, allocation, addresses, charts, detail views, drop alerts or price flash while locked. No navigation under it.
- USB while locked: `get`, `set`, `refresh`, `test_alert` and anything with addresses/balances → `{"ok":false,"error":"locked"}`; `hello` works; `status` cut-down (wifi, power, `lock`, `key_rssi`, `key_paired`). `factory_reset` and BOOT power-off stay allowed; factory reset also forgets the key.
- The IRK is a secret: never returned over serial, never logged.
- Device UI Spanish, configurator English. Never add private-key/seed fields.
- Pure logic builds in `[env:native]` (`build_src_filter`); `pio` commands need the sandbox disabled.

## Review Focus

1. Lock enabled with no paired key (or key forgotten) → device must not lock forever: `lock_enabled` is refused without a key, and forgetting the key turns the lock off. (Task 5 test + Task 4 command test on device.)
2. `millis()` wrap inside the debounce windows → no spurious lock/unlock. (Task 3 test `test_lock_wrap`.)
3. A single strong sighting from a passer-by-strength spike must not unlock; one weak reading must not lock. (Task 3 tests.)
4. BLE scanning starving WiFi → the 10 s price cadence must hold with the lock on. (Task 6 device check.)
5. Amounts visible for a moment at boot before the first sighting → must start locked. (Task 6 device check + Task 3 `test_starts_locked`.)

---

### Task 1: RPA resolver (pure)

**Files:**
- Create: `src/ble_rpa.h`, `src/ble_rpa.cpp`
- Create: `test/test_rpa/test_main.cpp`
- Modify: `platformio.ini` (`build_src_filter` adds `+<ble_rpa.cpp>`)

**Interfaces:**
- Produces: `namespace cw { void aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]); bool rpa_matches(const uint8_t irk[16], const uint8_t addr[6]); }` — `addr` in display order (MSB first, as printed `aa:bb:..`); returns false unless the top two bits of `addr[0]` are `01` (resolvable private address). Bluetooth `ah(k, r) = e(k, 0…0 ‖ r) mod 2^24`, hash = `addr[3..5]`, prand = `addr[0..2]`. AES byte order: Bluetooth's `e()` is big-endian; document in the header which order the API takes and keep the test vectors consistent with it.

- [ ] **Step 1: Write the failing tests** `test_aes_fips197` (FIPS-197 C.1: key `000102…0f`, plaintext `00112233445566778899aabbccddeeff` → `69c4e0d86a7b0430d8cdb78070b4c55a`) and `test_rpa` (Core spec Vol 3 Part H D.7: IRK `ec0234a357c8ad05341010a60a397d9b`, prand `708194`, hash `0dfbaa` → `rpa_matches(irk, {0x70,0x81,0x94,0x0d,0xfb,0xaa})` true; flip one hash bit → false; a static-random address `{0xC0,…}` → false; a different IRK → false).
- [ ] **Step 2:** `pio test -e native -f test_rpa` → FAIL (compile: `ble_rpa.h` missing).
- [ ] **Step 3:** Implement a compact encrypt-only AES-128 (no tables beyond the S-box) and `rpa_matches` in `src/ble_rpa.cpp` (no Arduino deps).
- [ ] **Step 4:** `pio test -e native` → all pass.
- [ ] **Step 5:** Commit `ble_rpa: AES-128 and resolvable private address match`.

### Task 2: BLE key module + hardware spike (needs the owner)

**Files:**
- Create: `src/ble_key.h`, `src/ble_key.cpp`
- Modify: `platformio.ini` (`[env:t4-s3] lib_deps` adds `h2zero/NimBLE-Arduino@^1.4.2`), `src/main.cpp` (start), `src/serial_cmd.cpp` (`key_enroll`, `key_forget`, `key_status`)

**Interfaces:**
- Consumes: `cw::rpa_matches` (Task 1).
- Produces:
  - `void ble_key_start();` — init NimBLE, load IRK from NVS namespace `cw-key` (key `irk`, 16 bytes), start continuous passive scan (duplicates allowed) if paired.
  - `enum KeyEnroll : uint8_t { ENROLL_IDLE, ENROLL_WAITING, ENROLL_DONE, ENROLL_FAILED };`
  - `bool ble_key_enroll_start(uint32_t ms);` / `KeyEnroll ble_key_enroll_state();` — advertise connectable as HID keyboard (appearance 0x03C1, HID service 0x1812, name "Crypto Leaf"), bonding + secure connections, IO cap "no input/output"; on authentication complete read the peer's IRK from the NimBLE store (`ble_store_read_peer_sec`, `irk_present`), save to NVS, delete the bond, disconnect, stop advertising, start scanning.
  - `bool ble_key_paired();` `void ble_key_forget();` (erase NVS + bonds, stop scan)
  - `struct KeySighting { uint32_t ms; int8_t rssi; };` `bool ble_key_pop(KeySighting &out);` — sightings from the scan callback through a FreeRTOS queue (depth 16, drop when full) to the loop task.
  - `void ble_key_set_battery(bool on_battery);` — scan duty: USB interval 100 ms / window 50 ms; battery interval 1000 ms / window 100 ms.
- Serial: `{"cmd":"key_enroll"}` → `{"ok":true}` then starts 120 s; `{"cmd":"key_status"}` → `{"paired":bool,"enroll":"idle|waiting|done|failed","last_rssi":int,"last_age_ms":int}`; `{"cmd":"key_forget"}`. Log `[KEY] rssi=%d` for each sighting only while a `key_log` flag is on (`{"cmd":"key_log","on":true}`), never the IRK.

- [ ] **Step 1:** Add the lib, implement the module, wire `ble_key_start()` in `setup()` after `net_start`, drain `ble_key_pop` in `loop()` (Task 6 consumes it; for now only `key_status`'s last values), add the serial commands.
- [ ] **Step 2:** `pio run -e t4-s3` → SUCCESS; note RAM/flash use in the ledger (app must stay < partition size).
- [ ] **Step 3:** Upload. Device check: the 10 s price cadence (monitor `status` `prices_age_s` for 60 s) still holds with scanning on.
- [ ] **Step 4 (owner):** send `key_enroll`; owner opens iPhone Settings → Bluetooth, taps "Crypto Leaf", accepts. Expected: `key_status` → `paired:true, enroll:"done"`. Then the owner forgets the device on the iPhone; sightings must continue (`last_age_ms` stays small).
- [ ] **Step 5 (owner, spike measurements):** with `key_log` on, record for ~2 min each: iPhone on the desk screen on; screen locked on the desk; in a pocket at the desk; ~5 m away; ~10 m away / another room. Record sighting rate, max gap, median RSSI per case, and battery current if the PMU reports it. Write the table into the ledger.
- [ ] **Step 6 (gate):** If the max gap with the phone locked in a pocket at the desk exceeds ~25 s, or the 10 m and desk RSSI overlap, STOP and report to the owner before Task 3. Otherwise set the Task 3 constants from the table (rulings in the ledger).
- [ ] **Step 7:** Commit `ble_key: iPhone enrollment (IRK) and passive scan`.

### Task 3: Lock state machine (pure)

**Files:**
- Create: `src/lock_model.h`, `src/lock_model.cpp`, `test/test_lock/test_main.cpp`
- Modify: `platformio.ini` (`build_src_filter` adds `+<lock_model.cpp>`)

**Interfaces:**
- Produces:
  ```cpp
  namespace cw {
  struct LockParams { int8_t threshold; uint8_t hysteresis_db; uint32_t lock_after_ms; uint32_t unlock_window_ms; };
  class ProximityLock {
   public:
    void reset(uint32_t now_ms);                    // -> locked, no history
    void sighting(uint32_t now_ms, int8_t rssi);    // EMA alpha 0.3 of RSSI
    bool update(uint32_t now_ms, const LockParams &p);  // returns locked()
    bool locked() const; int8_t avg_rssi() const; bool seen() const;
  };
  LockParams lock_params(int8_t threshold, bool on_battery);  // 4 dB, 30000/60000 ms, 5000 ms
  }
  ```
  Rules: unlocked→locked when `now - last_good >= lock_after_ms` (good = sighting whose EMA ≥ threshold). locked→unlocked when ≥ 2 sightings with EMA ≥ threshold + hysteresis within the last `unlock_window_ms`. Times compared with unsigned subtraction. (Constants may be adjusted by Task 2 rulings.)

- [ ] **Step 1: Write the failing tests** (threshold −85, USB params):
  - `test_starts_locked`: after `reset(0)`, `update(1000)` → true.
  - `test_unlock_needs_two`: one sighting −60 at 1000 → still locked; second −60 at 2000 → `update(2000)` false.
  - `test_single_spike_no_unlock`: one −50 sighting, next sighting 6 s later → still locked after the first, (two not within 5 s).
  - `test_weak_reading_no_lock`: unlocked; one −95 reading at t+1 s (EMA stays ≥ −85 or not yet 30 s) → unlocked; at last_good+29 999 → unlocked; at last_good+30 000 → locked.
  - `test_hysteresis`: EMA settling at −83 (≥ threshold, < threshold+4) keeps an unlocked device unlocked but does not unlock a locked one.
  - `test_battery_slower`: battery params lock at 60 000, not 30 000.
  - `test_lock_wrap`: same as weak-reading test starting at `0xFFFFF000`.
- [ ] **Step 2:** `pio test -e native -f test_lock` → FAIL (missing header).
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** `pio test -e native` → all pass.
- [ ] **Step 5:** Commit `lock_model: debounced proximity lock state machine`.

### Task 4: Config fields

**Files:**
- Modify: `src/config_model.h/.cpp`, `test/test_config/test_main.cpp`

**Interfaces:**
- Produces: `CwConfig::lock_enabled` (bool, default false), `lock_rssi` (int8_t, −100..−40, default −85), `lock_show_prices` (bool, default true). JSON keys of the same names; errors `"lock_enabled must be bool"`, `"lock_rssi must be -100..-40"`, `"lock_show_prices must be bool"`.

- [ ] **Step 1:** Test `test_lock_settings`: defaults; apply `{"lock_enabled":true,"lock_rssi":-75,"lock_show_prices":false}` round-trips through `config_to_json`; `-39`, `-101`, `"x"`, `lock_enabled:1` rejected atomically.
- [ ] **Step 2:** Run → FAIL. **Step 3:** Implement. **Step 4:** `pio test -e native` → pass.
- [ ] **Step 5:** Commit `Config: lock_enabled, lock_rssi, lock_show_prices`.

### Task 5: Serial gating

**Files:**
- Modify: `src/serial_cmd.h/.cpp`, `src/main.cpp`

**Interfaces:**
- Consumes: `ble_key_paired()`, `ble_key_forget()` (Task 2); config fields (Task 4).
- Produces: `SerialHooks` gains `bool (*is_locked)();`. Rules:
  - locked: `get`, `set`, `refresh`, `test_alert`, `key_enroll`, `key_forget`, `scan`, `wifi_test` → `{"ok":false,"error":"locked"}`; `status` → only `wifi, ip, rssi, power, lock, key_rssi, key_paired`; `hello`, `reboot`, `power_off`, `factory_reset`, `key_status` work.
  - `set` with `lock_enabled:true` while `!ble_key_paired()` → `{"ok":false,"error":"pair your iPhone first"}`.
  - `key_forget` also saves `lock_enabled=false`.
  - `factory_reset` also calls `ble_key_forget()`.
  - `status` (unlocked) adds `lock` (`off|locked|unlocked`), `key_rssi` (avg, 0 = never seen), `key_paired`.
- [ ] **Step 1:** Implement; build `pio run -e t4-s3` → SUCCESS.
- [ ] **Step 2:** Device check by script (no debug bypass in the build; the locked replies are checked with the real lock in Task 6): `set lock_enabled:true` without a key → `pair your iPhone first`; after enrollment → ok; `key_forget` → `get` shows `lock_enabled:false`.
- [ ] **Step 3:** Commit `Serial: lock-aware commands and status`.

### Task 6: Lock screen and main loop

**Files:**
- Modify: `src/ui.h/.cpp`, `src/main.cpp`, `test/render/render_main.cpp`

**Interfaces:**
- Consumes: `ProximityLock`, `lock_params` (Task 3); `ble_key_pop`, `ble_key_set_battery` (Task 2).
- Produces: `void ui_show_lock(bool locked, bool show_prices);` — full-screen view (like `s_splash`, above everything incl. alert; absorbs touches), padlock (`LV_SYMBOL_` or drawn), "Bloqueado" FS(32), "Acercá tu llave" FS(16) C_TX2; when `show_prices`, three rows `BTC  47.728  ▲ 1,2 %` refreshed by `ui_render`. Hiding it restores the previous view.
- main: `g_lock` (`ProximityLock`), `reset(millis())` at boot; each loop drain sightings into it, `update(now, lock_params(g_cfg.lock_rssi, on_battery))` when `g_cfg.lock_enabled`, else unlocked; on change `ui_show_lock`. When enabled, call `ui_show_lock(true, …)` before the splash hides so amounts never show. While locked skip `check_drop_alerts` and `check_price_flash`'s UI call (keep their baselines updating so unlocking doesn't fire stale alerts). `is_locked` hook returns the state. Turning the lock on from the configurator happens while the key is near → `reset` + immediate sightings unlock within the unlock window.

- [ ] **Step 1:** Render scene `lock` (with and without prices) in `test/render`, convert with the scratchpad `rgb2png.py`, inspect landscape + portrait large font: nothing overflows.
- [ ] **Step 2:** Implement main wiring; `pio run -e t4-s3` → SUCCESS; upload.
- [ ] **Step 3 (owner):** enable the lock (−85). Expected: unlocked at the desk; walk away ~10 m / another room → locked within ~30–40 s; come back → unlocked within ~5 s; reboot with phone away → lock screen right after the splash, no amounts visible; while locked `get` → `error:"locked"`, `status` cut-down. Price cadence still ~10 s (`status` when unlocked).
- [ ] **Step 4:** Commit `UI: proximity lock screen`.

### Task 7: Configurator + README

**Files:**
- Modify: `configurator/index.html`, `README.md`

- [ ] **Step 1:** "Bluetooth lock" section: status line (Not paired / Paired; key signal −68 dBm), "Pair my iPhone" (sends `key_enroll`, shows: "On your iPhone: Settings → Bluetooth → tap *Crypto Leaf* → Pair. Then you can tap ⓘ → Forget This Device.", polls `key_status` every 2 s until done/failed/120 s), "Forget iPhone", checkbox "Lock when my iPhone is away" (disabled until paired), distance select (Near −60 / ~5 m −75 / ~10 m −85), "Use current signal" (sets `lock_rssi = key_rssi − 5`, clamped), checkbox "Show market prices while locked". When any reply is `error:"locked"`: banner "Device locked — bring your iPhone closer (signal …)". `node --check` on the extracted script → OK.
- [ ] **Step 2:** README: feature bullet, Preferences rows, Using the device bullet (how it locks, ~ distances, lost iPhone → factory reset), serial table (`key_*` commands, locked errors, status fields), config table rows.
- [ ] **Step 3:** Commit `Configurator and README: Bluetooth lock`.

## Closing checks

- `pio test -e native` → all pass; `pio run -e t4-s3` → SUCCESS.
- Device: lock off by default after upgrade (existing config) — dashboard unchanged.
- Final whole-branch review, then (owner already asked for this flow) upload, push, PR, merge to `main`.
