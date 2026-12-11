#include "serial_cmd.h"

#include <Arduino.h>
#include <WiFi.h>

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
    String out = "@CW ";
    serializeJson(doc, out);
    out += '\n';
    serial_lock();
    Serial.print(out);
    serial_unlock();
}

static void fill_status(JsonObject o) {
    PortfolioState st;
    net_snapshot_force(st);
    static const char *PH[] = {"no_config", "connecting", "online", "offline"};
    o["wifi"] = PH[st.phase];
    o["ip"] = st.ip;
    o["rssi"] = st.rssi;
    uint32_t now = millis();
    o["balances_age_s"] = st.balances_at_ms ? (long)((now - st.balances_at_ms) / 1000) : -1;
    o["prices_age_s"] = st.prices_at_ms ? (long)((now - st.prices_at_ms) / 1000) : -1;
    o["next_balances_s"] = st.balances_at_ms ? (long)((int32_t)(st.next_balances_ms - now) / 1000) : -1;
    o["total_usd"] = portfolio_total(st);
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
        CwConfig next = *s_h.cfg;
        if (!config_apply_json(next, req["config"].as<JsonVariantConst>(), err, sizeof err)) {
            res["ok"] = false;
            res["error"] = err;
        } else if (!storage_save(next)) {
            res["ok"] = false;
            res["error"] = "could not write flash";
        } else {
            bool reboot = next.rotation != s_h.cfg->rotation;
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
        fill_status(res["status"].to<JsonObject>());
    } else if (!strcmp(cmd, "refresh")) {
        if (s_h.on_refresh) s_h.on_refresh();
        res["ok"] = true;
    } else if (!strcmp(cmd, "scan")) {
        if (WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
        int n = WiFi.scanNetworks(false, false);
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
    } else if (!strcmp(cmd, "reboot")) {
        res["ok"] = true;
        reply(res);
        Serial.flush();
        delay(200);
        ESP.restart();
    } else if (!strcmp(cmd, "factory_reset")) {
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
