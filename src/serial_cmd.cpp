#include "serial_cmd.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include "ble_key.h"
#include "net.h"
#include "storage.h"

#ifndef CW_FW_VERSION
#define CW_FW_VERSION "1.0.0"
#endif

static SerialHooks s_h;
static SemaphoreHandle_t s_out_mtx;

void serial_lock() { if (s_out_mtx) xSemaphoreTakeRecursive(s_out_mtx, portMAX_DELAY); }
void serial_unlock() { if (s_out_mtx) xSemaphoreGiveRecursive(s_out_mtx); }
static char s_line[3072];
static size_t s_len = 0;
static bool s_overflow = false;

static void reply(JsonDocument &doc) {
    // ArduinoJson 7 serializeJson() replaces a String's content rather than appending,
    // so serialize first and add the "@CW " frame prefix afterwards.
    String js;
    serializeJson(doc, js);
    String out = "@CW ";
    out += js;
    out += '\n';
    serial_lock();
    Serial.print(out);
    serial_unlock();
}

static bool locked() { return s_h.is_locked && s_h.is_locked(); }

static bool key_seen_recently() {
    int8_t rssi;
    uint32_t age;
    return ble_key_last(rssi, age) && age < 10000;
}

static void fill_lock(JsonObject o) {
    o["lock"] = !s_h.cfg->lock_enabled ? "off" : locked() ? "locked" : "unlocked";
    o["key_rssi"] = s_h.key_rssi ? s_h.key_rssi() : 0;
    o["key_paired"] = ble_key_paired();
}

// While locked: connection and lock state only, no amounts or addresses.
// Smallest DMA-capable free block seen (sampled from the loop): display transfers need 32 KB.
static uint32_t s_dma_block_min = UINT32_MAX;
void serial_cmd_sample_heap() {
    uint32_t b = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
    if (b < s_dma_block_min) s_dma_block_min = b;
}

static void fill_status_locked(JsonObject o) {
    static const char *PH[] = {"no_config", "connecting", "online", "offline"};
    static PortfolioState st;
    net_snapshot_force(st);
    o["wifi"] = PH[st.phase];
    o["ip"] = st.ip;
    o["rssi"] = st.rssi;
    o["power"] = net_on_battery() ? "battery" : "usb";
    fill_lock(o);
}

static void fill_status(JsonObject o) {
    // static: PortfolioState holds every chart series (KBs) and the loop task stack is small.
    // Only ever called from the loop task, so no reentrancy.
    static PortfolioState st;
    net_snapshot_force(st);
    static const char *PH[] = {"no_config", "connecting", "online", "offline"};
    o["wifi"] = PH[st.phase];
    o["ip"] = st.ip;
    o["rssi"] = st.rssi;
    uint32_t now = millis();
    o["balances_age_s"] = st.balances_at_ms ? (long)((now - st.balances_at_ms) / 1000) : -1;
    o["prices_age_s"] = st.prices_at_ms ? (long)((now - st.prices_at_ms) / 1000) : -1;
    o["next_balances_s"] = st.balances_at_ms ? (long)((int32_t)(st.next_balances_ms - now) / 1000) : -1;
    o["dma_free"] = heap_caps_get_free_size(MALLOC_CAP_DMA);
    o["dma_block"] = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
    o["dma_block_min"] = s_dma_block_min;
    o["next_prices_s"] = st.next_prices_ms ? (long)((int32_t)(st.next_prices_ms - now) / 1000) : -1;
    o["power"] = net_on_battery() ? "battery" : "usb";
    fill_lock(o);
    o["total_usd"] = portfolio_total(st);
    o["currency"] = cw::fiat_code((cw::Fiat)s_h.cfg->currency);
    o["fx"] = st.fx_ok ? st.fx : 0;  // 0 = rate not known yet
    uint8_t c2 = s_h.cfg->currency2;
    o["currency2"] = c2 < cw::FIAT_COUNT ? cw::fiat_code((cw::Fiat)c2) : "";
    o["fx2"] = st.fx2_ok ? st.fx2 : 0;
    static const char *K[] = {"btc", "eth", "sol"};
    JsonObject as = o["assets"].to<JsonObject>();
    for (int a = 0; a < cw::ASSET_COUNT; ++a) {
        JsonObject x = as[K[a]].to<JsonObject>();
        x["price"] = st.assets[a].price;
        x["balance"] = st.assets[a].balance;
        x["value_usd"] = asset_value(st, (cw::Asset)a);
        JsonArray w = x["wallets"].to<JsonArray>();
        for (int i = 0; i < s_h.cfg->wallet_count[a]; ++i) {
            JsonObject wi = w.add<JsonObject>();
            wi["address"] = s_h.cfg->wallets[a][i].address;
            wi["balance"] = st.assets[a].wallets[i].balance;
            wi["ok"] = st.assets[a].wallets[i].ok;
            if (st.assets[a].wallets[i].err[0]) wi["error"] = st.assets[a].wallets[i].err;
        }
    }
}

static void handle(const char *line) {
    JsonDocument req, res;
    DeserializationError e = deserializeJson(req, line);
    if (e) {
        res["ok"] = false;
        res["error"] = String("bad json: ") + e.c_str();
        reply(res);
        return;
    }
    res["id"] = req["id"];
    const char *cmd = req["cmd"] | "";
    res["cmd"] = cmd;

    static const char *OPEN_WHEN_LOCKED[] = {"hello", "status", "key_status", "reboot", "power_off", "factory_reset"};
    bool open = false;
    for (const char *c : OPEN_WHEN_LOCKED) open |= !strcmp(cmd, c);
    if (!open && locked()) {
        res["ok"] = false;
        res["error"] = "locked";
        reply(res);
        return;
    }

    if (!strcmp(cmd, "hello")) {
        res["ok"] = true;
        res["device"] = "crypto-wallet-leaf";
        res["fw"] = CW_FW_VERSION;
        res["mac"] = WiFi.macAddress();
        res["max_wallets"] = CW_MAX_WALLETS;
    } else if (!strcmp(cmd, "get")) {
        res["ok"] = true;
        config_to_json(*s_h.cfg, res["config"].to<JsonObject>(), false);
    } else if (!strcmp(cmd, "set")) {
        char err[96] = "";
        static CwConfig next;  // static: ~2 KB, keep it off the loop task stack
        next = *s_h.cfg;
        if (!config_apply_json(next, req["config"].as<JsonVariantConst>(), err, sizeof err)) {
            res["ok"] = false;
            res["error"] = err;
        } else if (next.lock_enabled && !ble_key_paired()) {
            res["ok"] = false;
            res["error"] = "pair your iPhone first";
        } else if (next.lock_enabled && !s_h.cfg->lock_enabled && !key_seen_recently()) {
            res["ok"] = false;  // turning it on with the phone out of range would lock right away
            res["error"] = "bring your iPhone near the device first";
        } else if (!storage_save(next)) {
            res["ok"] = false;
            res["error"] = "could not write flash";
        } else {
            bool reboot = next.rotation != s_h.cfg->rotation || next.font_size != s_h.cfg->font_size;  // UI is built once
            *s_h.cfg = next;
            res["ok"] = true;
            res["reboot"] = reboot;
            config_to_json(next, res["config"].to<JsonObject>(), false);
            reply(res);
            if (s_h.on_config_saved) s_h.on_config_saved(reboot);
            return;
        }
    } else if (!strcmp(cmd, "status")) {
        res["ok"] = true;
        if (locked()) fill_status_locked(res["status"].to<JsonObject>());
        else fill_status(res["status"].to<JsonObject>());
    } else if (!strcmp(cmd, "refresh")) {
        if (s_h.on_refresh) s_h.on_refresh();
        res["ok"] = true;
    } else if (!strcmp(cmd, "scan")) {
        if (WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
        int n = WiFi.scanNetworks(false, false);
        if (n < 0 && WiFi.status() != WL_CONNECTED) {
            // The radio can't scan while it keeps retrying a network that doesn't connect
            // (wrong/absent stored Wi-Fi). Drop that attempt; the net task retries in ~30 s.
            WiFi.disconnect(false);
            delay(100);
            n = WiFi.scanNetworks(false, false);
        }
        JsonArray arr = res["networks"].to<JsonArray>();
        for (int i = 0; i < n && i < 20; ++i) {
            String ssid = WiFi.SSID(i);
            if (ssid.isEmpty()) continue;
            bool dup = false;
            for (JsonObject o : arr) if (ssid == (const char *)o["ssid"]) { dup = true; break; }
            if (dup) continue;
            JsonObject o = arr.add<JsonObject>();
            o["ssid"] = ssid;
            o["rssi"] = WiFi.RSSI(i);
            o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
        }
        WiFi.scanDelete();
        res["ok"] = n >= 0;
    } else if (!strcmp(cmd, "ui_bench")) {
        res["ok"] = s_h.ui_bench != nullptr;
        if (s_h.ui_bench) s_h.ui_bench(res["bench"].to<JsonObject>());
    } else if (!strcmp(cmd, "power_off")) {
        res["ok"] = s_h.on_power_off != nullptr;
        reply(res);
        Serial.flush();
        if (s_h.on_power_off) s_h.on_power_off();
        return;
    } else if (!strcmp(cmd, "test_alert")) {
        if (s_h.on_test_alert) s_h.on_test_alert(req["rise"] | false);
        res["ok"] = s_h.on_test_alert != nullptr;
    } else if (!strcmp(cmd, "wifi_test")) {
        // {"cmd":"wifi_test","ssid":"...","password":"..."}; password omitted + same
        // SSID as stored = test the stored password. Replies when the test ends.
        const char *ssid = req["ssid"] | "";
        const char *pass = req["password"] | "";
        if (!req["password"].is<const char *>() && !strcmp(ssid, s_h.cfg->wifi_ssid)) pass = s_h.cfg->wifi_pass;
        if (!ssid[0] || strlen(ssid) > 32 || strlen(pass) > 64) {
            res["ok"] = false;
            res["error"] = "bad ssid/password";
        } else if (!net_wifi_test_start(req["id"] | 0, ssid, pass)) {
            res["ok"] = false;
            res["error"] = "test already running";
        } else {
            return;  // reply sent from serial_cmd_poll() when the net task finishes
        }
    } else if (!strcmp(cmd, "key_enroll")) {
        res["ok"] = ble_key_enroll_start(120000);
        if (!res["ok"]) res["error"] = "enrollment already running";
    } else if (!strcmp(cmd, "key_status")) {
        static const char *E[] = {"idle", "waiting", "done", "failed"};
        res["ok"] = true;
        res["paired"] = ble_key_paired();
        res["enroll"] = E[ble_key_enroll_state()];
        int8_t rssi; uint32_t age;
        bool seen = ble_key_last(rssi, age);
        res["last_rssi"] = seen ? rssi : 0;
        res["last_age_ms"] = seen ? (long)age : -1;
        uint32_t adv, rpa; bool scanning;
        ble_key_counters(adv, rpa, scanning);
        res["scanning"] = scanning;
        res["adv_seen"] = adv;
        res["rpa_seen"] = rpa;
    } else if (!strcmp(cmd, "key_forget")) {
        ble_key_forget();
        res["ok"] = true;
        if (s_h.cfg->lock_enabled) {  // without a key the lock could never open
            s_h.cfg->lock_enabled = false;
            storage_save(*s_h.cfg);
            reply(res);
            if (s_h.on_config_saved) s_h.on_config_saved(false);
            return;
        }
    } else if (!strcmp(cmd, "key_log")) {
        ble_key_set_log(req["on"] | false);
        res["ok"] = true;
    } else if (!strcmp(cmd, "reboot")) {
        res["ok"] = true;
        reply(res);
        Serial.flush();
        delay(200);
        ESP.restart();
    } else if (!strcmp(cmd, "factory_reset")) {
        ble_key_forget();
        storage_erase();
        res["ok"] = true;
        reply(res);
        Serial.flush();
        delay(200);
        ESP.restart();
    } else {
        res["ok"] = false;
        res["error"] = "unknown cmd";
    }
    reply(res);
}

void serial_cmd_init(const SerialHooks &h) {
    s_h = h;
    if (!s_out_mtx) s_out_mtx = xSemaphoreCreateRecursiveMutex();
}

void serial_cmd_poll() {
    WifiTestResult t;
    if (net_wifi_test_poll(t)) {
        JsonDocument r;
        r["id"] = t.id;
        r["cmd"] = "wifi_test";
        r["ok"] = true;
        r["connected"] = t.ok;
        if (t.ok) {
            r["ip"] = t.ip;
            r["rssi"] = t.rssi;
            r["internet"] = t.internet;
        } else {
            r["reason"] = t.reason;
        }
        reply(r);
    }
    while (Serial.available()) {
        int c = Serial.read();
        if (c == '\r') continue;
        if (c == '\n') {
            s_line[s_len] = 0;
            if (s_overflow) {
                JsonDocument r;
                r["ok"] = false;
                r["error"] = "line too long";
                reply(r);
            } else if (s_len && s_line[0] == '{') {
                handle(s_line);
            }
            s_len = 0;
            s_overflow = false;
            continue;
        }
        if (s_len + 1 < sizeof s_line) s_line[s_len++] = (char)c;
        else s_overflow = true;
    }
}
