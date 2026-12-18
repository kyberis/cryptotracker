#include "config_model.h"

#include <stdio.h>
#include <string.h>

using namespace cw;

static const char *KEYS[ASSET_COUNT] = {"btc", "eth", "sol"};

static void copy(char *dst, size_t n, const char *src) {
    snprintf(dst, n, "%s", src ? src : "");
}

void config_defaults(CwConfig &c) {
    memset(&c, 0, sizeof c);
    c.balance_interval_min = 5;
    c.price_interval_s = 10;
    c.battery_interval_min = 5;
    c.battery_screen_s = 15;
    c.brightness = 200;
    c.rotation = 1;  // landscape, USB-C on the left
    c.font_size = 1;
    c.currency2 = EUR;
    c.alert_drop_pct = 5;
    c.alert_window_h = 6;
    c.alert_rise_pct = 5;
    c.flash_enabled = true;
    c.flash_red_pct = 0.5f;
    c.lock_rssi = -85;
    c.lock_show_prices = true;
    copy(c.tz, sizeof c.tz, "CET-1CEST,M3.5.0,M10.5.0/3");
    c.tls_verify = true;
    copy(c.btc_api, sizeof c.btc_api, "https://mempool.space/api");
    copy(c.eth_rpc, sizeof c.eth_rpc, "https://ethereum-rpc.publicnode.com");
    copy(c.sol_rpc, sizeof c.sol_rpc, CW_DEFAULT_SOL_RPC);
}

bool config_has_wifi(const CwConfig &c) { return c.wifi_ssid[0] != 0; }

int config_total_wallets(const CwConfig &c) {
    int n = 0;
    for (int a = 0; a < ASSET_COUNT; ++a) n += c.wallet_count[a];
    return n;
}

uint32_t config_price_every_ms(const CwConfig &c, bool on_battery) {
    return on_battery ? c.battery_interval_min * 60000UL : c.price_interval_s * 1000UL;
}

uint32_t config_balance_every_ms(const CwConfig &c, bool on_battery) {
    uint16_t m = c.balance_interval_min;
    if (on_battery && c.battery_interval_min > m) m = c.battery_interval_min;
    return m * 60000UL;
}

bool config_screen_off(const CwConfig &c, bool on_battery, uint32_t idle_ms) {
    return on_battery && c.battery_screen_s && idle_ms >= c.battery_screen_s * 1000UL;
}

static bool valid_url(const char *u) {
    return u && strncmp(u, "https://", 8) == 0 && strlen(u) > 10 && strlen(u) < CW_URL_LEN;
}

bool config_alert_changed(const CwConfig &a, const CwConfig &b) {
    return a.alert_drop_pct != b.alert_drop_pct || a.alert_rise_pct != b.alert_rise_pct ||
           a.alert_window_h != b.alert_window_h;
}

bool config_apply_json(CwConfig &live, JsonVariantConst in, char *err, size_t err_len) {
    CwConfig c = live;  // work on a copy: all-or-nothing
    if (!in.is<JsonObjectConst>()) { snprintf(err, err_len, "config must be an object"); return false; }

    JsonVariantConst wifi = in["wifi"];
    if (!wifi.isNull()) {
        if (wifi["ssid"].is<const char *>()) {
            const char *s = wifi["ssid"];
            if (strlen(s) > 32) { snprintf(err, err_len, "SSID too long"); return false; }
            copy(c.wifi_ssid, sizeof c.wifi_ssid, s);
        }
        if (wifi["password"].is<const char *>()) {
            const char *p = wifi["password"];
            if (strlen(p) > 64) { snprintf(err, err_len, "Wi-Fi password too long"); return false; }
            copy(c.wifi_pass, sizeof c.wifi_pass, p);
        }
    }

    JsonVariantConst wl = in["wallets"];
    if (!wl.isNull()) {
        for (int a = 0; a < ASSET_COUNT; ++a) {
            JsonVariantConst arr = wl[KEYS[a]];
            if (arr.isNull()) continue;
            if (!arr.is<JsonArrayConst>()) { snprintf(err, err_len, "wallets.%s must be an array", KEYS[a]); return false; }
            if (arr.size() > CW_MAX_WALLETS) { snprintf(err, err_len, "max %d %s wallets", CW_MAX_WALLETS, asset_symbol((Asset)a)); return false; }
            uint8_t n = 0;
            for (JsonVariantConst w : arr.as<JsonArrayConst>()) {
                const char *addr = w.is<const char *>() ? w.as<const char *>() : (const char *)(w["address"] | "");
                const char *label = w.is<const char *>() ? "" : (const char *)(w["label"] | "");
                if (!addr[0]) continue;
                if (strlen(addr) >= CW_ADDR_LEN || !is_valid_address((Asset)a, addr)) {
                    snprintf(err, err_len, "invalid %s address: %.20s", asset_symbol((Asset)a), addr);
                    return false;
                }
                copy(c.wallets[a][n].address, CW_ADDR_LEN, addr);
                copy(c.wallets[a][n].label, CW_LABEL_LEN, label);
                n++;
            }
            for (uint8_t i = n; i < CW_MAX_WALLETS; ++i) memset(&c.wallets[a][i], 0, sizeof(CwWallet));
            c.wallet_count[a] = n;
        }
    }

    if (in["balance_interval_min"].is<int>()) {
        int m = in["balance_interval_min"];
        if (m < 1 || m > 60) { snprintf(err, err_len, "balance_interval_min must be 1..60"); return false; }
        c.balance_interval_min = (uint16_t)m;
    }
    if (!in["price_interval_s"].isNull()) {
        int s = in["price_interval_s"].is<int>() ? in["price_interval_s"].as<int>() : -1;
        if (s < 10 || s > 600) { snprintf(err, err_len, "price_interval_s must be 10..600"); return false; }
        c.price_interval_s = (uint16_t)s;
    }
    if (!in["battery_interval_min"].isNull()) {
        int m = in["battery_interval_min"].is<int>() ? in["battery_interval_min"].as<int>() : -1;
        if (m < 1 || m > 60) { snprintf(err, err_len, "battery_interval_min must be 1..60"); return false; }
        c.battery_interval_min = (uint16_t)m;
    }
    if (!in["battery_screen_s"].isNull()) {
        int v = in["battery_screen_s"].is<int>() ? in["battery_screen_s"].as<int>() : -1;
        if (v != 0 && (v < 5 || v > 600)) { snprintf(err, err_len, "battery_screen_s must be 0 or 5..600"); return false; }
        c.battery_screen_s = (uint16_t)v;
    }
    if (in["brightness"].is<int>()) {
        int b = in["brightness"];
        if (b < 8 || b > 255) { snprintf(err, err_len, "brightness must be 8..255"); return false; }
        c.brightness = (uint8_t)b;
    }
    if (in["rotation"].is<int>()) {
        int r = in["rotation"];
        if (r < 0 || r > 3) { snprintf(err, err_len, "rotation must be 0..3"); return false; }
        c.rotation = (uint8_t)r;
    }
    if (in["currency"].is<const char *>()) {
        Fiat f;
        if (!fiat_from_code(in["currency"], f)) { snprintf(err, err_len, "unsupported currency"); return false; }
        c.currency = f;
    }
    if (!in["currency2"].isNull()) {
        const char *code = in["currency2"].is<const char *>() ? in["currency2"].as<const char *>() : nullptr;
        Fiat f;
        if (code && !code[0]) c.currency2 = CW_CURRENCY2_OFF;
        else if (code && fiat_from_code(code, f)) c.currency2 = f;
        else { snprintf(err, err_len, "unsupported currency2"); return false; }
    }
    if (in["alert_drop_pct"].is<int>()) {
        int d = in["alert_drop_pct"];
        if (d < 0 || d > 50) { snprintf(err, err_len, "alert_drop_pct must be 0..50"); return false; }
        c.alert_drop_pct = (uint8_t)d;
    }
    if (in["alert_rise_pct"].is<int>()) {
        int d = in["alert_rise_pct"];
        if (d < 0 || d > 50) { snprintf(err, err_len, "alert_rise_pct must be 0..50"); return false; }
        c.alert_rise_pct = (uint8_t)d;
    }
    if (!in["alert_window_h"].isNull()) {
        int w = in["alert_window_h"].is<int>() ? in["alert_window_h"].as<int>() : -1;
        if (w != 1 && w != 2 && w != 4 && w != 6 && w != 12 && w != 24) {
            snprintf(err, err_len, "alert_window_h must be 1,2,4,6,12 or 24");
            return false;
        }
        c.alert_window_h = (uint8_t)w;
    }
    if (!in["flash_enabled"].isNull()) {
        if (!in["flash_enabled"].is<bool>()) { snprintf(err, err_len, "flash_enabled must be bool"); return false; }
        c.flash_enabled = in["flash_enabled"];
    }
    if (!in["flash_red_pct"].isNull()) {
        double r = (in["flash_red_pct"].is<float>() || in["flash_red_pct"].is<int>()) ? in["flash_red_pct"].as<double>() : -1;
        if (r < 0.1 - 1e-9 || r > 10 + 1e-9) { snprintf(err, err_len, "flash_red_pct must be 0.1..10"); return false; }
        c.flash_red_pct = (float)r;
    }
    for (const char *k : {"lock_enabled", "lock_show_prices"}) {
        if (!in[k].isNull() && !in[k].is<bool>()) { snprintf(err, err_len, "%s must be bool", k); return false; }
    }
    if (!in["lock_rssi"].isNull()) {
        int r = in["lock_rssi"].is<int>() ? in["lock_rssi"].as<int>() : 0;
        if (r < -100 || r > -60) { snprintf(err, err_len, "lock_rssi must be -100..-60"); return false; }
        c.lock_rssi = (int8_t)r;
    }
    if (!in["lock_enabled"].isNull()) c.lock_enabled = in["lock_enabled"];
    if (!in["lock_show_prices"].isNull()) c.lock_show_prices = in["lock_show_prices"];
    if (in["font_size"].is<int>()) {
        int f = in["font_size"];
        if (f < 0 || f > 2) { snprintf(err, err_len, "font_size must be 0..2"); return false; }
        c.font_size = (uint8_t)f;
    }
    if (in["tz"].is<const char *>()) {
        const char *tz = in["tz"];
        if (!tz[0] || strlen(tz) >= sizeof c.tz) { snprintf(err, err_len, "invalid tz"); return false; }
        copy(c.tz, sizeof c.tz, tz);
    }
    if (in["tls_verify"].is<bool>()) c.tls_verify = in["tls_verify"];

    JsonVariantConst ep = in["endpoints"];
    if (!ep.isNull()) {
        char *dst[ASSET_COUNT] = {c.btc_api, c.eth_rpc, c.sol_rpc};
        for (int a = 0; a < ASSET_COUNT; ++a) {
            if (!ep[KEYS[a]].is<const char *>()) continue;
            const char *u = ep[KEYS[a]];
            if (!valid_url(u)) { snprintf(err, err_len, "endpoints.%s must be an https:// URL", KEYS[a]); return false; }
            copy(dst[a], CW_URL_LEN, u);
            size_t l = strlen(dst[a]);
            if (l && dst[a][l - 1] == '/') dst[a][l - 1] = 0;
            // The official public Solana RPC now answers 403 to most clients: migrate the old default.
            if (a == SOL && !strcmp(dst[a], "https://api.mainnet-beta.solana.com")) copy(dst[a], CW_URL_LEN, CW_DEFAULT_SOL_RPC);
        }
    }

    live = c;
    return true;
}

void config_to_json(const CwConfig &c, JsonObject out, bool include_secrets) {
    JsonObject wifi = out["wifi"].to<JsonObject>();
    wifi["ssid"] = c.wifi_ssid;
    wifi["has_password"] = c.wifi_pass[0] != 0;
    if (include_secrets) wifi["password"] = c.wifi_pass;
    JsonObject wl = out["wallets"].to<JsonObject>();
    for (int a = 0; a < ASSET_COUNT; ++a) {
        JsonArray arr = wl[KEYS[a]].to<JsonArray>();
        for (int i = 0; i < c.wallet_count[a]; ++i) {
            JsonObject w = arr.add<JsonObject>();
            w["address"] = c.wallets[a][i].address;
            w["label"] = c.wallets[a][i].label;
        }
    }
    out["balance_interval_min"] = c.balance_interval_min;
    out["price_interval_s"] = c.price_interval_s;
    out["battery_interval_min"] = c.battery_interval_min;
    out["battery_screen_s"] = c.battery_screen_s;
    out["brightness"] = c.brightness;
    out["rotation"] = c.rotation;
    out["font_size"] = c.font_size;
    out["alert_drop_pct"] = c.alert_drop_pct;
    out["alert_window_h"] = c.alert_window_h;
    out["alert_rise_pct"] = c.alert_rise_pct;
    out["flash_enabled"] = c.flash_enabled;
    out["lock_enabled"] = c.lock_enabled;
    out["lock_rssi"] = c.lock_rssi;
    out["lock_show_prices"] = c.lock_show_prices;
    out["flash_red_pct"] = c.flash_red_pct;
    out["currency"] = fiat_code((Fiat)c.currency);
    out["currency2"] = c.currency2 < FIAT_COUNT ? fiat_code((Fiat)c.currency2) : "";
    out["tz"] = c.tz;
    out["tls_verify"] = c.tls_verify;
    JsonObject ep = out["endpoints"].to<JsonObject>();
    ep["btc"] = c.btc_api;
    ep["eth"] = c.eth_rpc;
    ep["sol"] = c.sol_rpc;
}
