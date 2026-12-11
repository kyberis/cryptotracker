// Crypto Wallet Leaf — BTC / ETH / SOL wallet tracker for the LilyGO T4-S3.
// Core 1: LVGL UI + USB-serial configurator protocol. Core 0: network task.
#include <Arduino.h>
#include <LV_Helper.h>
#include <LilyGo_AMOLED.h>
#include <WiFi.h>

#include "net.h"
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

static uint32_t clock_ms() { return millis(); }

static int battery_percent(float v) {
    if (v >= 4.15f) return 100;
    if (v <= 3.30f) return 0;
    if (v >= 3.95f) return 80 + (int)((v - 3.95f) / 0.20f * 20);
    if (v >= 3.80f) return 50 + (int)((v - 3.80f) / 0.15f * 30);
    if (v >= 3.60f) return 20 + (int)((v - 3.60f) / 0.20f * 30);
    return (int)((v - 3.30f) / 0.30f * 20);
}

static bool needs_setup() { return !config_has_wifi(g_cfg) || config_total_wallets(g_cfg) == 0; }

static void on_config_saved(bool reboot) {
    g_cfg_changed = true;
    g_reboot = reboot;
}

static void on_refresh() { net_request_refresh(); }

void setup() {
    Serial.begin(115200);
    Serial.setRxBufferSize(4096);
    delay(200);
    Serial.println("Crypto Wallet Leaf booting...");

    storage_load(g_cfg);

    // Always the 2.41" RM690B0 path (generic begin() may mis-detect the panel).
    if (!amoled.beginAMOLED_241(true /* disable_sd */, false)) {
        Serial.println("AMOLED init failed");
        for (;;) delay(1000);
    }
    amoled.setRotation(g_cfg.rotation);  // before LVGL so it picks up width/height
    amoled.disp_wakeup();
    amoled.setBrightness(g_cfg.brightness);
    beginLvglHelper(amoled);

    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(g_device_id, sizeof g_device_id, "CW-%02X%02X", mac[4], mac[5]);

    serial_cmd_init({&g_cfg, on_config_saved, on_refresh});
    ui_init(clock_ms);
    ui_set_refresh_cb(on_refresh);
    net_start(g_cfg);

    net_snapshot_force(g_state);
    g_version = g_state.version;
    ui_render(g_state, g_cfg);
    ui_show_setup(needs_setup(), g_device_id);
    CW_LOG("[BOOT] %s  %dx%d  wallets=%d  wifi=%s\n", g_device_id, amoled.width(), amoled.height(),
                  config_total_wallets(g_cfg), g_cfg.wifi_ssid);
}

void loop() {
    static uint32_t last_tick = 0, last_batt = 0, last_shift = 0;
    static int8_t shift = 0;
    uint32_t now = millis();

    serial_cmd_poll();

    if (g_cfg_changed) {
        g_cfg_changed = false;
        if (g_reboot) {
            ui_toast("Guardado - reiniciando...");
            lv_timer_handler();
            delay(800);
            ESP.restart();
        }
        amoled.setBrightness(g_cfg.brightness);
        net_update_config(g_cfg);
        ui_show_setup(needs_setup(), g_device_id);
        ui_render(g_state, g_cfg);
        ui_toast("Configuracion guardada");
    }

    if (net_snapshot(g_state, g_version)) {
        g_version = g_state.version;
        ui_render(g_state, g_cfg);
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

    lv_timer_handler();
    delay(5);
}
