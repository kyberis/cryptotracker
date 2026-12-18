// Crypto Wallet Leaf — BTC / ETH / SOL wallet tracker for the LilyGO T4-S3.
// Core 1: LVGL UI + USB-serial configurator protocol. Core 0: network task.
#include <Arduino.h>
#include <LV_Helper.h>
#include <LilyGo_AMOLED.h>
#include <WiFi.h>
#include <driver/rtc_io.h>
#include <esp_heap_caps.h>
#include <esp_sleep.h>

#include "ble_key.h"
#include "lock_model.h"
#include "net.h"
#include "price_signal.h"
#include "serial_cmd.h"
#include "storage.h"
#include "ui.h"

LilyGo_Class amoled;
static CwConfig g_cfg;
static PortfolioState g_state;
static uint32_t g_version = 0;
static char g_device_id[16];
static volatile bool g_cfg_changed = false;
static volatile bool g_reboot = false;
static volatile bool g_power_off = false;

static uint32_t clock_ms() { return millis(); }

// ── display flush ───────────────────────────────────────────────────────────
// LVGL renders into a PSRAM buffer. Sent straight to the panel, each 32 KB SPI chunk needs a
// temporary DMA copy in internal RAM; with WiFi/TLS and BLE running the largest free block is
// often ~10 KB, the allocation fails and the chunk is silently dropped, leaving stale pixels
// (the red that stayed after a drop alert, colored streaks during refreshes). So we copy a few
// rows at a time into this fixed internal buffer and send from there: no allocation at all.
static const uint32_t FLUSH_PX = 3072;  // 6 KB: 4 rows landscape, 6 portrait (16 KB starved WiFi/BLE of RAM)
static DRAM_ATTR uint16_t s_flush_buf[FLUSH_PX];

static void flush_rows(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
    uint32_t w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
    uint32_t rows = (FLUSH_PX / w) & ~1u;  // even: the panel wants even-aligned windows (LV_Helper's rounder)
    if (rows < 2) rows = 2;               // w <= 600, so 2 rows always fit
    const uint16_t *src = (const uint16_t *)px;
    for (uint32_t y = 0; y < h; y += rows) {
        uint32_t n = h - y < rows ? h - y : rows;
        memcpy(s_flush_buf, src + y * w, n * w * sizeof(uint16_t));
        amoled.pushColors(a->x1, a->y1 + y, w, n, s_flush_buf);
    }
    lv_disp_flush_ready(drv);
}

static int battery_percent(float v) {
    if (v >= 4.15f) return 100;
    if (v <= 3.30f) return 0;
    if (v >= 3.95f) return 80 + (int)((v - 3.95f) / 0.20f * 20);
    if (v >= 3.80f) return 50 + (int)((v - 3.80f) / 0.15f * 30);
    if (v >= 3.60f) return 20 + (int)((v - 3.60f) / 0.20f * 30);
    return (int)((v - 3.30f) / 0.30f * 20);
}

static bool needs_setup() { return !config_has_wifi(g_cfg) || config_total_wallets(g_cfg) == 0; }

static int8_t g_alert_level[cw::ASSET_COUNT];
static CwConfig g_alert_cfg;  // config the alert levels were reached under

static void on_config_saved(bool reboot) {
    g_cfg_changed = true;
    g_reboot = reboot;
}

static void on_refresh() { net_request_refresh(); }

// Proximity lock: engaged when enabled and the paired iPhone is away.
static cw::ProximityLock g_lock;
static bool g_on_battery = false;
// A paired key is required too: without one the lock could never open.
static bool is_locked() { return g_cfg.lock_enabled && ble_key_paired() && g_lock.locked(); }
static int8_t key_rssi() { return g_lock.avg_rssi(); }

// ── power off (deep sleep) ──────────────────────────────────────────────────
// BOOT (GPIO0) held ~3 s or the configurator's "Power off": screen + Wi-Fi off, chip in
// deep sleep. Pressing BOOT again wakes it, which is a normal boot (splash and all).
static const gpio_num_t BOOT_PIN = GPIO_NUM_0;
static const uint32_t POWER_HOLD_MS = 3000;

static void on_power_off() { g_power_off = true; }

// ── screen on/off ───────────────────────────────────────────────────────────
// The screen never turns itself off (on USB or battery): a short BOOT press toggles it.
// Touches don't wake it, so a pocket can't; an alert, a test alert or a saved config do.
// While off, LVGL isn't run (nothing is flushed to the sleeping panel) and touch is ignored;
// widgets still update and the screen is redrawn whole on wake.
static bool g_screen_off = false;

static lv_indev_t *touch_indev() {
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) return i;
    return nullptr;
}

static void screen_wake() {
    if (!g_screen_off) return;
    g_screen_off = false;
    amoled.disp_wakeup();
    delay(120);  // panel needs this after sleep-out before pixels
    lv_obj_invalidate(lv_scr_act());
    lv_timer_handler();
    amoled.setBrightness(g_cfg.brightness);
    if (lv_indev_t *t = touch_indev()) lv_indev_enable(t, true);
    CW_LOG("[SCREEN] on\n");
}

static void screen_sleep() {
    if (g_screen_off) return;
    g_screen_off = true;
    if (lv_indev_t *t = touch_indev()) lv_indev_enable(t, false);
    amoled.setBrightness(0);
    amoled.disp_sleep();
    CW_LOG("[SCREEN] off\n");
}

static void power_off() {
    CW_LOG("[POWER] off\n");
    ui_toast("Apagando...");
    for (int i = 0; i < 40; ++i) { lv_timer_handler(); delay(20); }
    // Wait for BOOT to be released, or the low level would wake the chip right away.
    while (digitalRead(BOOT_PIN) == LOW) delay(10);
    delay(80);
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    amoled.sleep(true);  // panel sleep-in, panel power off, PMU ADC off, touch sleep
    rtc_gpio_pullup_en(BOOT_PIN);
    rtc_gpio_pulldown_dis(BOOT_PIN);
    esp_sleep_enable_ext0_wakeup(BOOT_PIN, 0);
    Serial.flush();
    esp_deep_sleep_start();
}

// BOOT: a short press (released before 0.8 s) toggles the screen; holding ~3 s powers off.
static void poll_boot_button() {
    static uint32_t down_at = 0;
    static bool hinted = false;
    static bool armed = false;  // ignore the press that woke the chip until BOOT is released once
    if (digitalRead(BOOT_PIN) == LOW) {
        if (!armed) return;
        if (!down_at) down_at = millis();
        uint32_t held = millis() - down_at;
        if (held > 800 && !hinted) {
            hinted = true;
            screen_wake();  // so the hint (and the power-off toast) can be seen
            ui_toast("Mantener para apagar...");
        }
        if (held >= POWER_HOLD_MS) power_off();
    } else {
        if (down_at && !hinted && millis() - down_at >= 30) {  // 30 ms: debounce
            if (g_screen_off) screen_wake();
            else screen_sleep();
        }
        armed = true;
        down_at = 0;
        hinted = false;
    }
}

// Serial "ui_bench": smoothness test on the real panel.
static void on_ui_bench(JsonObject o) {
    screen_wake();
    UiBench b;
    ui_bench(b);
    o["full_avg_ms"] = b.full_avg_ms;
    o["full_max_ms"] = b.full_max_ms;
    JsonArray pg = o["page_ms"].to<JsonArray>();
    for (uint32_t ms : b.page_ms) pg.add(ms);
    o["alert_fps"] = b.alert_fps;
    o["alert_frame_max_ms"] = b.alert_frame_max_ms;
    o["alert_close_ms"] = b.alert_close_ms;
    o["dma_block"] = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
}

// Configurator "Test alert": same screen as a real drop (or rise), on the coin you hold most
// of (by value), at the configured threshold. Doesn't touch the real alert state.
static void on_test_alert(bool rise) {
    int pick = 0;
    double best = -1;
    for (int a = 0; a < cw::ASSET_COUNT; ++a) {
        double v = asset_value(g_state, (cw::Asset)a);
        if (g_cfg.wallet_count[a] && v > best) { best = v; pick = a; }
    }
    uint8_t step = rise ? g_cfg.alert_rise_pct : g_cfg.alert_drop_pct;
    double pct = ((double)(step ? step : 5) + 0.4) * (rise ? 1 : -1);
    CW_LOG("[ALERT] test %s %+.1f%%\n", cw::asset_symbol((cw::Asset)pick), pct);
    screen_wake();
    ui_show_price_alert((cw::Asset)pick, pct, g_cfg.alert_window_h, 8000);
}

// The serial command handler and LVGL both run here; 8 KB (default) overflowed on "set".
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

void setup() {
    Serial.begin(115200);
    Serial.setRxBufferSize(4096);
    delay(200);
    Serial.println("Crypto Wallet Leaf booting...");
    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0) Serial.println("[POWER] woke up (BOOT)");
    rtc_gpio_deinit(BOOT_PIN);  // back to a normal GPIO after a deep-sleep wake
    pinMode(BOOT_PIN, INPUT_PULLUP);

    storage_load(g_cfg);
    g_alert_cfg = g_cfg;

    // Always the 2.41" RM690B0 path (generic begin() may mis-detect the panel).
    if (!amoled.beginAMOLED_241(true /* disable_sd */, false)) {
        Serial.println("AMOLED init failed");
        for (;;) delay(1000);
    }
    amoled.setRotation(g_cfg.rotation);  // before LVGL so it picks up width/height
    amoled.disp_wakeup();
    amoled.setBrightness(g_cfg.brightness);
    beginLvglHelper(amoled);
    lv_disp_get_default()->driver->flush_cb = flush_rows;

    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(g_device_id, sizeof g_device_id, "CW-%02X%02X", mac[4], mac[5]);

    serial_cmd_init({&g_cfg, on_config_saved, on_refresh, on_test_alert, on_power_off, is_locked, key_rssi, on_ui_bench});
    ui_set_font_size(g_cfg.font_size);
    uint8_t range_dash, range_det;
    storage_load_ranges(range_dash, range_det);
    ui_set_ranges(range_dash, range_det, storage_save_ranges);
    ui_init(clock_ms);
    ui_set_refresh_cb(on_refresh);
    net_set_on_battery(!amoled.isVbusIn());
    net_start(g_cfg);
    ble_key_set_battery(!amoled.isVbusIn());
    ble_key_start();
    g_lock.reset(millis());
    ui_show_lock(is_locked(), g_cfg.lock_show_prices);  // before the splash hides: never flash amounts

    net_snapshot_force(g_state);
    g_version = g_state.version;
    ui_render(g_state, g_cfg);
    ui_show_setup(needs_setup(), g_device_id);
    CW_LOG("[BOOT] %s  %dx%d  wallets=%d  wifi=%s\n", g_device_id, amoled.width(), amoled.height(),
                  config_total_wallets(g_cfg), g_cfg.wifi_ssid);
}

// Boot splash stays at least SPLASH_MIN_MS; then it goes as soon as amounts can be shown
// (prices known, from flash or the network) or there is nothing to show (setup screen),
// and never longer than SPLASH_MAX_MS. Charts may still be loading behind it.
static const uint32_t SPLASH_MIN_MS = 2000, SPLASH_MAX_MS = 12000;
static bool splash_done() {
    if (millis() < SPLASH_MIN_MS) return false;
    if (needs_setup() || millis() > SPLASH_MAX_MS) return true;
    for (auto &a : g_state.assets) if (a.price_ok) return true;
    return false;
}

// Price alerts, per held coin, over the last alert_window_h hours:
//  - drop (red): N%, 2N%, 3N%... below the window high; re-arms once back above -(N-1)%.
//  - rise (green): M%, 2M%... above the window low; re-arms once back under +(M-1)%.
// One alert per level. If both fire in one round the drop wins (the rise re-fires only at its
// next level). Only on fresh network prices: values restored from flash at boot never trigger it.
static int8_t g_rise_level[cw::ASSET_COUNT];
static uint32_t g_alert_prices_at = 0;
static void check_price_alerts(bool show) {
    if ((!g_cfg.alert_drop_pct && !g_cfg.alert_rise_pct) || !g_state.prices_at_ms ||
        g_state.prices_at_ms == g_alert_prices_at)
        return;
    g_alert_prices_at = g_state.prices_at_ms;
    int drop_a = -1, rise_a = -1;
    int8_t drop_lvl = 0, rise_lvl = 0;
    double drop_pct = 0, rise_pct = 0;
    for (int a = 0; a < cw::ASSET_COUNT; ++a) {
        const AssetState &as = g_state.assets[a];
        if (!as.price_ok || !as.peak_ok || g_cfg.wallet_count[a] == 0) continue;
        if (g_cfg.alert_drop_pct) {
            double d = cw::drop_from_peak_pct(as.peak_win, as.price);
            int8_t lvl = cw::next_alert_level(g_alert_level[a], d, g_cfg.alert_drop_pct);
            if (lvl > g_alert_level[a] && lvl > drop_lvl) { drop_lvl = lvl; drop_a = a; drop_pct = d; }
            g_alert_level[a] = lvl;
        }
        if (g_cfg.alert_rise_pct) {
            double r = cw::rise_from_low_pct(as.low_win, as.price);
            int8_t lvl = cw::next_alert_level(g_rise_level[a], -r, g_cfg.alert_rise_pct);
            if (lvl > g_rise_level[a] && lvl > rise_lvl) { rise_lvl = lvl; rise_a = a; rise_pct = r; }
            g_rise_level[a] = lvl;
        }
    }
    int a = drop_a >= 0 ? drop_a : rise_a;
    double pct = drop_a >= 0 ? drop_pct : rise_pct;
    if (a < 0 || !show) return;
    CW_LOG("[ALERT] %s %+.2f%% vs %uh %s\n", cw::asset_symbol((cw::Asset)a), pct, (unsigned)g_cfg.alert_window_h,
           pct < 0 ? "high" : "low");
    screen_wake();  // an alert turns the screen on
    ui_show_price_alert((cw::Asset)a, pct, g_cfg.alert_window_h, 8000);
}

// Price-update flash: compares each fresh network price with the previous one from the
// network (never with prices restored from flash, so the first round after boot is silent).
// Baseline prices for the tile flash: the update ~1 minute before (see cw::flash_due).
static double g_flash_prev[cw::ASSET_COUNT];
static uint32_t g_flash_prices_at = 0, g_flash_base_at = 0;
static void check_price_flash(bool show) {
    if (!g_state.prices_at_ms || g_state.prices_at_ms == g_flash_prices_at) return;
    g_flash_prices_at = g_state.prices_at_ms;
    bool first = !g_flash_base_at;
    if (!first && !cw::flash_due(g_flash_base_at, g_state.prices_at_ms)) return;
    g_flash_base_at = g_state.prices_at_ms;
    for (int a = 0; a < cw::ASSET_COUNT; ++a) {
        const AssetState &as = g_state.assets[a];
        if (!as.price_ok) continue;
        if (show && !first && g_cfg.flash_enabled)
            ui_flash_price((cw::Asset)a, cw::classify_move(g_flash_prev[a], as.price, g_cfg.flash_red_pct));
        g_flash_prev[a] = as.price;
    }
}

void loop() {
    static uint32_t last_tick = 0, last_batt = 0, last_shift = 0, last_vbus = 0;
    static bool splash = true;
    if (splash && splash_done()) { splash = false; ui_show_splash(false); }
    static int8_t shift = 0;
    uint32_t now = millis();

    serial_cmd_poll();
    serial_cmd_sample_heap();
    ble_key_poll();
    for (KeySighting k; ble_key_pop(k);) g_lock.sighting(k.ms, k.rssi);
    g_lock.update(millis(), cw::lock_params(g_cfg.lock_rssi, g_on_battery));
    {
        static int8_t shown = -1;  // -1 unknown, else locked | show_prices << 1
        int8_t want = (int8_t)(is_locked() | (g_cfg.lock_show_prices << 1));
        net_set_private(want & 1);
        if (want != shown) {
            if (shown >= 0 && (want & 1) != (shown & 1)) CW_LOG("[LOCK] %s\n", want & 1 ? "locked" : "unlocked");
            shown = want;
            ui_show_lock(want & 1, want & 2);
        }
    }
    poll_boot_button();
    if (g_power_off) power_off();

    if (g_cfg_changed) {
        g_cfg_changed = false;
        if (g_reboot) {
            ui_toast("Guardado - reiniciando...");
            lv_timer_handler();
            delay(800);
            ESP.restart();
        }
        if (config_alert_changed(g_alert_cfg, g_cfg)) {  // new threshold/window
            memset(g_alert_level, 0, sizeof g_alert_level);
            memset(g_rise_level, 0, sizeof g_rise_level);
        }
        g_alert_cfg = g_cfg;
        amoled.setBrightness(g_cfg.brightness);
        net_update_config(g_cfg);
        ui_show_setup(needs_setup(), g_device_id);
        ui_render(g_state, g_cfg);
        ui_toast("Configuracion guardada");
        screen_wake();
    }

    if (net_snapshot(g_state, g_version)) {
        g_version = g_state.version;
        ui_render(g_state, g_cfg);
        // While locked the baselines keep moving (no stale alert on unlock) but nothing is shown.
        check_price_flash(!splash && !is_locked());
        if (!splash) check_price_alerts(!is_locked());
    }

    // Power source: checked often so plugging in speeds prices up within seconds.
    if (now - last_vbus >= 2000) {
        last_vbus = now;
        bool vbus = amoled.isVbusIn();
        if (vbus == net_on_battery()) {  // source changed: refresh the battery icon now
            last_batt = 0;
        }
        net_set_on_battery(!vbus);
        ble_key_set_battery(!vbus);
        g_on_battery = !vbus;
    }
    if (now - last_batt > 30000 || !last_batt) {
        last_batt = now;
        float v = amoled.getBattVoltage() / 1000.0f;
        bool vbus = amoled.isVbusIn();
        ui_set_battery(battery_percent(v), amoled.isCharging(), !vbus);
    }
    if (now - last_tick >= 1000) {
        last_tick = now;
        ui_tick();
    }
    // AMOLED burn-in protection: nudge the whole screen by a few pixels.
    if (now - last_shift > 10UL * 60 * 1000) {
        last_shift = now;
        shift = (shift + 1) % 5;
        lv_obj_set_style_translate_x(lv_scr_act(), shift - 2, 0);
        lv_obj_set_style_translate_y(lv_scr_act(), 2 - shift, 0);
    }

    if (!g_screen_off) lv_timer_handler();
    delay(g_screen_off ? 20 : 5);
}
