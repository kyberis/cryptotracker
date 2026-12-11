#include "net.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "root_cas.h"
#include "serial_cmd.h"

using namespace cw;

static const char *PRICE_BASES[] = {"https://data-api.binance.vision", "https://api.binance.com"};
static const uint32_t PRICE_EVERY_MS = 60UL * 1000;
static const uint32_t CHART_EVERY_MS = 15UL * 60 * 1000;
static const uint32_t WIFI_RETRY_MS = 15UL * 1000;
static const char *RANGE_QUERY[RANGE_COUNT] = {"interval=15m&limit=96", "interval=2h&limit=84", "interval=8h&limit=90"};

static SemaphoreHandle_t s_mtx;
static PortfolioState s_state;      // guarded by s_mtx
static CwConfig s_cfg;              // guarded by s_mtx
static volatile bool s_cfg_dirty = false;
static volatile bool s_refresh = false;

// ── helpers ─────────────────────────────────────────────────────────────────
struct Lock {
    Lock() { xSemaphoreTake(s_mtx, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_mtx); }
};

static void publish() { s_state.version++; }

// Performs an HTTPS request; returns HTTP status (negative on transport error).
static int https(const char *url, const char *post_body, String &out, bool tls_verify) {
    WiFiClientSecure client;
    if (tls_verify) client.setCACert(CW_ROOT_CAS);
    else client.setInsecure();
    client.setTimeout(12);
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(12000);
    http.setUserAgent("crypto-wallet-leaf/1.0");
    if (!http.begin(client, url)) return -100;
    int code;
    if (post_body) {
        http.addHeader("Content-Type", "application/json");
        code = http.POST((uint8_t *)post_body, strlen(post_body));
    } else {
        code = http.GET();
    }
    if (code > 0) out = http.getString();
    http.end();
    return code;
}

static bool fetch_balance(Asset a, const char *addr, const CwConfig &cfg, double &bal, char *err, size_t errn) {
    String body;
    char url[CW_URL_LEN + CW_ADDR_LEN + 16];
    char rpc[256];
    int code;
    bool ok = false;
    switch (a) {
        case BTC:
            snprintf(url, sizeof url, "%s/address/%s", cfg.btc_api, addr);
            code = https(url, nullptr, body, cfg.tls_verify);
            ok = code == 200 && parse_esplora_balance(body.c_str(), bal);
            break;
        case ETH:
            snprintf(rpc, sizeof rpc, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"eth_getBalance\",\"params\":[\"%s\",\"latest\"]}", addr);
            code = https(cfg.eth_rpc, rpc, body, cfg.tls_verify);
            ok = code == 200 && parse_eth_rpc_balance(body.c_str(), bal);
            break;
        case SOL:
            snprintf(rpc, sizeof rpc, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"getBalance\",\"params\":[\"%s\",{\"commitment\":\"confirmed\"}]}", addr);
            code = https(cfg.sol_rpc, rpc, body, cfg.tls_verify);
            ok = code == 200 && parse_solana_balance(body.c_str(), bal);
            break;
        default:
            code = -1;
    }
    if (!ok) {
        if (code == 200) snprintf(err, errn, "respuesta invalida");
        else if (code == 429) snprintf(err, errn, "limite de peticiones (429)");
        else if (code < 0) snprintf(err, errn, "sin conexion (%d)", code);
        else snprintf(err, errn, "HTTP %d", code);
    } else {
        err[0] = 0;
    }
    return ok;
}

// ── persistence of last known balances (shown instantly after a reboot) ────
static void save_balances() {
    Preferences p;
    if (!p.begin("cw-bal", false)) return;
    for (int a = 0; a < ASSET_COUNT; ++a)
        for (int i = 0; i < CW_MAX_WALLETS; ++i) {
            char k[8];
            snprintf(k, sizeof k, "b%d%d", a, i);
            const WalletState &w = s_state.assets[a].wallets[i];
            if (w.ever_ok && p.getDouble(k, -1) != w.balance) p.putDouble(k, w.balance);
        }
    p.end();
}

static void restore_balances() {
    Preferences p;
    if (!p.begin("cw-bal", true)) return;
    for (int a = 0; a < ASSET_COUNT; ++a) {
        AssetState &as = s_state.assets[a];
        as.balance = 0;
        for (int i = 0; i < s_cfg.wallet_count[a]; ++i) {
            char k[8];
            snprintf(k, sizeof k, "b%d%d", a, i);
            double v = p.getDouble(k, -1);
            if (v >= 0) { as.wallets[i].balance = v; as.wallets[i].ever_ok = true; as.balance += v; }
        }
    }
    p.end();
}

static void clear_saved_balances() {
    Preferences p;
    if (p.begin("cw-bal", false)) { p.clear(); p.end(); }
}

// ── fetch rounds ────────────────────────────────────────────────────────────
static void round_balances(const CwConfig &cfg) {
    for (int a = 0; a < ASSET_COUNT; ++a) {
        for (int i = 0; i < cfg.wallet_count[a]; ++i) {
            double bal = 0;
            char err[40];
            bool ok = fetch_balance((Asset)a, cfg.wallets[a][i].address, cfg, bal, err, sizeof err);
            CW_LOG("[BAL] %s #%d %s -> %s %.8f %s\n", asset_symbol((Asset)a), i,
                          cfg.wallets[a][i].address, ok ? "OK" : "FAIL", bal, err);
            Lock l;
            WalletState &w = s_state.assets[a].wallets[i];
            w.ok = ok;
            snprintf(w.err, sizeof w.err, "%s", err);
            if (ok) { w.balance = bal; w.ever_ok = true; }
        }
        Lock l;
        AssetState &as = s_state.assets[a];
        as.balance = 0;
        for (int i = 0; i < cfg.wallet_count[a]; ++i)
            if (as.wallets[i].ever_ok) as.balance += as.wallets[i].balance;
        publish();
    }
    Lock l;
    s_state.balances_at_ms = millis();
    save_balances();
    publish();
}

static bool round_prices(bool tls_verify) {
    for (const char *base : PRICE_BASES) {
        String body;
        String url = String(base) + "/api/v3/ticker/24hr?symbols=%5B%22BTCUSDT%22,%22ETHUSDT%22,%22SOLUSDT%22%5D";
        int code = https(url.c_str(), nullptr, body, tls_verify);
        Ticker t[ASSET_COUNT];
        if (code == 200 && parse_tickers(body.c_str(), t)) {
            Lock l;
            for (int a = 0; a < ASSET_COUNT; ++a) {
                if (!t[a].ok) continue;
                AssetState &as = s_state.assets[a];
                as.price = t[a].price;
                as.change_pct = t[a].change_pct;
                as.high24 = t[a].high;
                as.low24 = t[a].low;
                as.price_ok = true;
            }
            s_state.prices_at_ms = millis();
            publish();
            return true;
        }
        CW_LOG("[PRICE] %s -> %d\n", base, code);
    }
    return false;
}

static void round_charts(bool tls_verify) {
    static float buf[CW_CHART_MAX];
    for (int a = 0; a < ASSET_COUNT; ++a)
        for (int r = 0; r < RANGE_COUNT; ++r) {
            for (const char *base : PRICE_BASES) {
                String body;
                String url = String(base) + "/api/v3/klines?symbol=" + asset_pair((Asset)a) + "&" + RANGE_QUERY[r];
                if (https(url.c_str(), nullptr, body, tls_verify) != 200) continue;
                int n = parse_kline_closes(body.c_str(), buf, CW_CHART_MAX);
                if (n < 2) continue;
                Lock l;
                memcpy(s_state.assets[a].chart[r], buf, n * sizeof(float));
                s_state.assets[a].chart_n[r] = n;
                publish();
                break;
            }
        }
}

// ── task ────────────────────────────────────────────────────────────────────
static void wifi_connect(const CwConfig &cfg) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("crypto-wallet-leaf");
    WiFi.begin(cfg.wifi_ssid, cfg.wifi_pass);
    configTzTime(cfg.tz, "pool.ntp.org", "time.google.com");
    CW_LOG("[WIFI] connecting to '%s'\n", cfg.wifi_ssid);
}

static void net_task(void *) {
    CwConfig cfg;
    { Lock l; cfg = s_cfg; }
    uint32_t last_prices = 0, last_charts = 0, last_balances = 0, last_wifi_try = 0;
    bool first_round = true;
    if (config_has_wifi(cfg)) { wifi_connect(cfg); last_wifi_try = millis(); }

    for (;;) {
        if (s_cfg_dirty) {
            CwConfig old = cfg;
            { Lock l; cfg = s_cfg; s_cfg_dirty = false; }
            bool wifi_changed = strcmp(old.wifi_ssid, cfg.wifi_ssid) || strcmp(old.wifi_pass, cfg.wifi_pass);
            bool wallets_changed = memcmp(old.wallets, cfg.wallets, sizeof cfg.wallets) ||
                                   memcmp(old.wallet_count, cfg.wallet_count, sizeof cfg.wallet_count);
            if (wallets_changed) {
                clear_saved_balances();
                Lock l;
                for (auto &as : s_state.assets) { memset(as.wallets, 0, sizeof as.wallets); as.balance = 0; }
                publish();
            }
            if (wifi_changed && config_has_wifi(cfg)) { wifi_connect(cfg); last_wifi_try = millis(); }
            if (strcmp(old.tz, cfg.tz)) configTzTime(cfg.tz, "pool.ntp.org");
            s_refresh = true;
        }

        uint32_t now = millis();
        bool online = WiFi.status() == WL_CONNECTED;
        {
            Lock l;
            NetPhase ph = !config_has_wifi(cfg) ? NET_NO_CONFIG : online ? NET_ONLINE
                        : (now - last_wifi_try < WIFI_RETRY_MS) ? NET_CONNECTING : NET_OFFLINE;
            int8_t rssi = online ? (int8_t)WiFi.RSSI() : 0;
            if (ph != s_state.phase || abs(rssi - s_state.rssi) > 4) {
                s_state.phase = ph;
                s_state.rssi = rssi;
                snprintf(s_state.ip, sizeof s_state.ip, "%s", online ? WiFi.localIP().toString().c_str() : "");
                publish();
            }
        }

        if (!online) {
            if (config_has_wifi(cfg) && now - last_wifi_try > WIFI_RETRY_MS * 2) {
                wifi_connect(cfg);
                last_wifi_try = now;
            }
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        uint32_t bal_every = (uint32_t)cfg.balance_interval_min * 60UL * 1000UL;
        bool force = s_refresh;
        s_refresh = false;

        if (force || first_round || now - last_prices >= PRICE_EVERY_MS) {
            { Lock l; s_state.fetching = true; publish(); }
            round_prices(cfg.tls_verify);
            last_prices = millis();
        }
        if (config_total_wallets(cfg) > 0 && (force || first_round || now - last_balances >= bal_every)) {
            { Lock l; s_state.fetching = true; publish(); }
            round_balances(cfg);
            last_balances = millis();
        }
        if (first_round || now - last_charts >= CHART_EVERY_MS) {
            round_charts(cfg.tls_verify);
            last_charts = millis();
        }
        first_round = false;
        {
            Lock l;
            s_state.next_balances_ms = last_balances + bal_every;
            if (s_state.fetching) { s_state.fetching = false; publish(); }
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

// ── public API ──────────────────────────────────────────────────────────────
void net_start(const CwConfig &cfg) {
    s_mtx = xSemaphoreCreateMutex();
    memset(&s_state, 0, sizeof s_state);
    s_cfg = cfg;
    restore_balances();
    s_state.phase = config_has_wifi(cfg) ? NET_CONNECTING : NET_NO_CONFIG;
    publish();
    // 12 KB stack: TLS handshakes (mbedTLS) are stack hungry.
    xTaskCreatePinnedToCore(net_task, "net", 12288, nullptr, 1, nullptr, 0);
}

void net_update_config(const CwConfig &cfg) {
    { Lock l; s_cfg = cfg; }
    s_cfg_dirty = true;
}

void net_request_refresh() { s_refresh = true; }

bool net_snapshot(PortfolioState &out, uint32_t known_version) {
    Lock l;
    if (s_state.version == known_version) return false;
    out = s_state;
    return true;
}

void net_snapshot_force(PortfolioState &out) {
    Lock l;
    out = s_state;
}
