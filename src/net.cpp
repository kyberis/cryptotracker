#include "net.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "price_signal.h"
#include "root_cas.h"
#include "serial_cmd.h"

using namespace cw;

static const char *PRICE_BASES[] = {"https://data-api.binance.vision", "https://api.binance.com"};
static const uint32_t CHART_EVERY_MS = 15UL * 60 * 1000;
static const uint32_t SLOW_EVERY_MS = 60UL * 1000;  // FX rates and the 1H chart: no need to follow fast price rounds
static const uint32_t WIFI_RETRY_MS = 15UL * 1000;
// Binance kline query per ChartRange (<= CW_CHART_MAX points).
static const char *RANGE_QUERY[RANGE_COUNT] = {"interval=1m&limit=60", "interval=15m&limit=48", "interval=15m&limit=96",
                                               "interval=2h&limit=84", "interval=8h&limit=90"};

static SemaphoreHandle_t s_mtx;
static PortfolioState s_state;      // guarded by s_mtx
static CwConfig s_cfg;              // guarded by s_mtx
static volatile bool s_cfg_dirty = false;
static volatile bool s_refresh = false;
static volatile bool s_on_battery = false;
static volatile bool s_private = false;  // proximity lock engaged: keep the portfolio out of logs  // set by the UI loop from the PMU (VBUS absent)

// Wi-Fi test request/result, guarded by s_mtx.
static bool s_test_pending = false, s_test_running = false, s_test_done = false;
static int32_t s_test_id;
static char s_test_ssid[33], s_test_pass[65];
static WifiTestResult s_test_res;
static volatile uint8_t s_disc_reason = 0;   // last STA disconnect reason (esp_wifi reason code)
static volatile uint8_t s_disc_repeat = 0;   // how many times in a row that same reason was seen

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

// Liquid-staking tokens counted as staked ETH. Rate selector "" = 1:1 with ETH (stETH rebases).
struct Lst { const char *token, *rate_sel; };
static const Lst LSTS[] = {
    {"0xae7ab96520DE3A18E5e111B5EaAb095312D7fE84", ""},          // Lido stETH
    {"0x7f39C581F595B53c5cb19bD0b3f8dA6c935E2Ca0", "0x035faf82"}, // Lido wstETH  stEthPerToken()
    {"0xae78736Cd615f374D3085123A210448E74Fc6393", "0xe6aa216c"}, // Rocket Pool rETH  getExchangeRate()
    {"0xBe9895146f7AF43049ca1c1AE358B0541Ea49704", "0x3ba0b9a9"}, // Coinbase cbETH  exchangeRate()
};
static const int N_LST = sizeof LSTS / sizeof LSTS[0];

// Everstake pooled staking (what Trezor Suite's "Stake ETH" uses). Per-address balances live on
// its Accounting contract (address from @everstake/wallet-sdk-ethereum). Staked ETH =
// autocompound (active + restaked rewards) + pending + pending-deposited + unclaimed withdraw request.
static const char *EVERSTAKE_ACCOUNTING = "0x7a7f0b3c23C23a31cFcb0c44709be70d4D545c6e";
static const char *EVERSTAKE_SEL[] = {"0x2fec7966",   // autocompoundBalanceOf(address)
                                      "0x59b8c763",   // pendingBalanceOf(address)
                                      "0x80f14ecc",   // pendingDepositedBalanceOf(address)
                                      "0x14cbc46a"};  // withdrawRequest(address) -> (requested, readyForClaim)
static const int N_EVS = sizeof EVERSTAKE_SEL / sizeof EVERSTAKE_SEL[0];

// One JSON-RPC batch: ETH balance, balanceOf() per LST, each LST's exchange rate, and the
// Everstake balances. ids: 1 = ETH balance, 2..1+N = token balances, 2+N..1+2N = rates,
// 2+2N..1+2N+E = Everstake.
static int fetch_eth_with_staking(const char *addr, const CwConfig &cfg, double &bal, double &staked, bool &ok) {
    static char body_req[3072];  // static: keep it off the (TLS-hungry) task stack
    int n = snprintf(body_req, sizeof body_req,
                     "[{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"eth_getBalance\",\"params\":[\"%s\",\"latest\"]}", addr);
    for (int i = 0; i < N_LST; ++i)
        n += snprintf(body_req + n, sizeof body_req - n,
                      ",{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"eth_call\",\"params\":[{\"to\":\"%s\","
                      "\"data\":\"0x70a08231000000000000000000000000%s\"},\"latest\"]}",
                      2 + i, LSTS[i].token, addr + 2);
    for (int i = 0; i < N_LST; ++i)
        if (LSTS[i].rate_sel[0])
            n += snprintf(body_req + n, sizeof body_req - n,
                          ",{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"eth_call\",\"params\":[{\"to\":\"%s\","
                          "\"data\":\"%s\"},\"latest\"]}",
                          2 + N_LST + i, LSTS[i].token, LSTS[i].rate_sel);
    for (int i = 0; i < N_EVS; ++i)
        n += snprintf(body_req + n, sizeof body_req - n,
                      ",{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"eth_call\",\"params\":[{\"to\":\"%s\","
                      "\"data\":\"%s000000000000000000000000%s\"},\"latest\"]}",
                      2 + 2 * N_LST + i, EVERSTAKE_ACCOUNTING, EVERSTAKE_SEL[i], addr + 2);
    snprintf(body_req + n, sizeof body_req - n, "]");

    String body;
    int code = https(cfg.eth_rpc, body_req, body, cfg.tls_verify);
    const int NV = 1 + 2 * N_LST + N_EVS;
    double v[NV];
    bool vok[NV];
    ok = code == 200 && parse_eth_batch(body.c_str(), v, vok, NV) && vok[0];
    if (!ok) return code;
    staked = 0;
    for (int i = 0; i < N_LST; ++i) {
        if (!vok[1 + i] || v[1 + i] <= 0) continue;
        double rate = 1.0;
        if (LSTS[i].rate_sel[0]) {
            if (!vok[1 + N_LST + i] || v[1 + N_LST + i] <= 0) continue;  // unknown rate: skip, don't guess
            rate = v[1 + N_LST + i];
        }
        staked += v[1 + i] * rate;
    }
    for (int i = 0; i < N_EVS; ++i)
        if (vok[1 + 2 * N_LST + i] && v[1 + 2 * N_LST + i] > 0) staked += v[1 + 2 * N_LST + i];
    bal = v[0] + staked;
    return code;
}

static bool fetch_balance(Asset a, const char *addr, const CwConfig &cfg, double &bal, double &staked, char *err, size_t errn) {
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
            code = fetch_eth_with_staking(addr, cfg, bal, staked, ok);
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
        if (code == 200) snprintf(err, errn, "invalid response");
        else if (code == 429) snprintf(err, errn, "rate limited (429)");
        else if (code < 0) snprintf(err, errn, "no connection (%d)", code);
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
            k[0] = 's';  // staked part (ETH liquid staking)
            if (w.ever_ok && p.getDouble(k, -1) != w.staked) p.putDouble(k, w.staked);
        }
    p.end();
}

static void restore_balances() {
    Preferences p;
    if (!p.begin("cw-bal", true)) return;
    for (int a = 0; a < ASSET_COUNT; ++a) {
        AssetState &as = s_state.assets[a];
        as.balance = 0;
        as.staked = 0;
        for (int i = 0; i < s_cfg.wallet_count[a]; ++i) {
            char k[8];
            snprintf(k, sizeof k, "b%d%d", a, i);
            double v = p.getDouble(k, -1);
            if (v >= 0) { as.wallets[i].balance = v; as.wallets[i].ever_ok = true; as.balance += v; }
            k[0] = 's';
            double st = p.getDouble(k, 0);
            if (v >= 0 && st > 0) { as.wallets[i].staked = st; as.staked += st; }
        }
    }
    p.end();
}

// Last prices + FX rate, so amounts can be shown right after boot (before Wi-Fi is up).
// Written at most every 10 min to spare the flash.
static void save_prices(uint8_t currency, uint8_t currency2) {
    static uint32_t last = 0;
    if (last && millis() - last < 10UL * 60 * 1000) return;
    last = millis();
    Preferences p;
    if (!p.begin("cw-bal", false)) return;
    for (int a = 0; a < ASSET_COUNT; ++a) {
        const AssetState &as = s_state.assets[a];
        if (!as.price_ok) continue;
        char k[8];
        double v[4] = {as.price, as.change_pct, as.high24, as.low24};
        for (int j = 0; j < 4; ++j) { snprintf(k, sizeof k, "p%d%d", a, j); p.putDouble(k, v[j]); }
    }
    if (s_state.fx_ok) { p.putDouble("fx", s_state.fx); p.putUChar("fxc", currency); }
    if (s_state.fx2_ok) { p.putDouble("fx2", s_state.fx2); p.putUChar("fx2c", currency2); }
    p.end();
}

static void restore_prices() {
    Preferences p;
    if (!p.begin("cw-bal", true)) return;
    for (int a = 0; a < ASSET_COUNT; ++a) {
        AssetState &as = s_state.assets[a];
        char k[8];
        double v[4];
        for (int j = 0; j < 4; ++j) { snprintf(k, sizeof k, "p%d%d", a, j); v[j] = p.getDouble(k, -1); }
        if (v[0] > 0) { as.price = v[0]; as.change_pct = v[1]; as.high24 = v[2]; as.low24 = v[3]; as.price_ok = true; }
    }
    double fx = p.getDouble("fx", -1);
    if (fx > 0 && p.getUChar("fxc", 255) == s_cfg.currency) { s_state.fx = fx; s_state.fx_ok = true; }
    double fx2 = p.getDouble("fx2", -1);
    if (fx2 > 0 && p.getUChar("fx2c", 255) == s_cfg.currency2) { s_state.fx2 = fx2; s_state.fx2_ok = true; }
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
            double bal = 0, staked = 0;
            char err[40];
            bool ok = fetch_balance((Asset)a, cfg.wallets[a][i].address, cfg, bal, staked, err, sizeof err);
            if (s_private)  // proximity lock engaged: no addresses or amounts on the serial log
                CW_LOG("[BAL] %s #%d -> %s %s\n", asset_symbol((Asset)a), i, ok ? "OK" : "FAIL", err);
            else
                CW_LOG("[BAL] %s #%d %s -> %s %.8f (staked %.8f) %s\n", asset_symbol((Asset)a), i,
                       cfg.wallets[a][i].address, ok ? "OK" : "FAIL", bal, staked, err);
            Lock l;
            WalletState &w = s_state.assets[a].wallets[i];
            w.ok = ok;
            snprintf(w.err, sizeof w.err, "%s", err);
            if (ok) { w.balance = bal; w.staked = staked; w.ever_ok = true; }
        }
        Lock l;
        AssetState &as = s_state.assets[a];
        as.balance = 0;
        as.staked = 0;
        for (int i = 0; i < cfg.wallet_count[a]; ++i)
            if (as.wallets[i].ever_ok) { as.balance += as.wallets[i].balance; as.staked += as.wallets[i].staked; }
        publish();
    }
    Lock l;
    s_state.balances_at_ms = millis();
    save_balances();
    publish();
}

// Display-currency rate (fiat per USD). Keeps the previous rate if a fetch fails.
// Display-currency units per USD. USD needs no request.
static bool fetch_fx(Fiat f, bool tls_verify, double &out) {
    bool inverse;
    const char *sym = fiat_fx_symbol(f, inverse);
    if (!sym) { out = 1; return true; }
    for (const char *base : PRICE_BASES) {
        String body, url = String(base) + "/api/v3/ticker/price?symbol=" + sym;
        double p;
        if (https(url.c_str(), nullptr, body, tls_verify) == 200 && parse_binance_price(body.c_str(), p) && p > 0) {
            out = inverse ? 1.0 / p : p;
            return true;
        }
    }
    CW_LOG("[FX] %s failed\n", sym);
    return false;
}

static void round_fx(const CwConfig &cfg) {
    double fx;
    if (fetch_fx((Fiat)cfg.currency, cfg.tls_verify, fx)) {
        Lock l;
        s_state.fx = fx;
        s_state.fx_ok = true;
        publish();
    }
    if (cfg.currency2 < FIAT_COUNT && fetch_fx((Fiat)cfg.currency2, cfg.tls_verify, fx)) {
        Lock l;
        s_state.fx2 = fx;
        s_state.fx2_ok = true;
        publish();
    }
}

static const char *TICKER_SYMBOLS = "symbols=%5B%22BTCUSDT%22,%22ETHUSDT%22,%22SOLUSDT%22%5D";

// 24h ticker (price, change, high/low) plus, when the drop alert is on, the rolling-window
// ticker whose highPrice is the alert reference. Both are written under one lock so the
// UI loop never sees a new price with an old window high.
static bool round_prices(const CwConfig &cfg) {
    for (const char *base : PRICE_BASES) {
        String body;
        String url = String(base) + "/api/v3/ticker/24hr?" + TICKER_SYMBOLS;
        int code = https(url.c_str(), nullptr, body, cfg.tls_verify);
        Ticker t[ASSET_COUNT];
        if (code != 200 || !parse_tickers(body.c_str(), t)) {
            CW_LOG("[PRICE] %s -> %d\n", base, code);
            continue;
        }
        Ticker w[ASSET_COUNT];
        bool win_ok = false;
        if (cfg.alert_drop_pct || cfg.alert_rise_pct) {
            char ws[8];
            fmt_window_size(cfg.alert_window_h, ws, sizeof ws);
            String wbody, wurl = String(base) + "/api/v3/ticker?" + TICKER_SYMBOLS + "&windowSize=" + ws;
            int wcode = https(wurl.c_str(), nullptr, wbody, cfg.tls_verify);
            win_ok = wcode == 200 && parse_tickers(wbody.c_str(), w);
            if (!win_ok) CW_LOG("[PRICE] window %s -> %d\n", base, wcode);
        }
        Lock l;
        for (int a = 0; a < ASSET_COUNT; ++a) {
            AssetState &as = s_state.assets[a];
            as.peak_ok = win_ok && w[a].ok && w[a].high > 0 && w[a].low > 0;
            as.peak_win = as.peak_ok ? w[a].high : 0;
            as.low_win = as.peak_ok ? w[a].low : 0;
            if (!t[a].ok) continue;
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
    return false;
}

// short_only: just the 1H chart (refreshed with every price round so it isn't stale).
static void round_charts(bool tls_verify, bool short_only) {
    static float buf[CW_CHART_MAX];
    for (int a = 0; a < ASSET_COUNT; ++a)
        for (int r = 0; r < (short_only ? RANGE_1H + 1 : RANGE_COUNT); ++r) {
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

// Tries the requested credentials, then restores the stored network.
// Returns true if it touched the Wi-Fi connection (caller resets its retry timer).
static bool run_wifi_test(const CwConfig &cfg) {
    char ssid[33], pass[65];
    int32_t id;
    {
        Lock l;
        if (!s_test_pending) return false;
        s_test_pending = false;
        s_test_running = true;
        memcpy(ssid, s_test_ssid, sizeof ssid);
        memcpy(pass, s_test_pass, sizeof pass);
        id = s_test_id;
    }
    WifiTestResult r = {};
    r.id = id;
    bool same = !strcmp(ssid, cfg.wifi_ssid) && !strcmp(pass, cfg.wifi_pass);
    bool touched = false;

    if (!(same && WiFi.status() == WL_CONNECTED)) {
        touched = true;
        CW_LOG("[WIFI] testing '%s'\n", ssid);
        WiFi.disconnect(true);
        WiFi.mode(WIFI_STA);
        s_disc_reason = 0;
        s_disc_repeat = 0;
        WiFi.begin(ssid, pass);
        uint32_t t0 = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
            uint8_t why = s_disc_reason;
            // Stop early only when the same definitive failure repeats: the first attempt of an
            // ESP32 often fails with a handshake/auth reason even with the right password.
            if (s_disc_repeat >= 2 &&
                (why == WIFI_REASON_NO_AP_FOUND || why == WIFI_REASON_AUTH_FAIL ||
                 why == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || why == WIFI_REASON_HANDSHAKE_TIMEOUT ||
                 why == WIFI_REASON_AUTH_EXPIRE))
                break;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    if (WiFi.status() == WL_CONNECTED) {
        r.ok = true;
        r.rssi = (int8_t)WiFi.RSSI();
        snprintf(r.ip, sizeof r.ip, "%s", WiFi.localIP().toString().c_str());
        IPAddress probe;
        r.internet = WiFi.hostByName("api.binance.com", probe) == 1;
    } else {
        uint8_t why = s_disc_reason;
        const char *reason = why == WIFI_REASON_NO_AP_FOUND ? "no_ap"
                           : (why == WIFI_REASON_AUTH_FAIL || why == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                              why == WIFI_REASON_HANDSHAKE_TIMEOUT || why == WIFI_REASON_AUTH_EXPIRE) ? "auth"
                           : "timeout";
        snprintf(r.reason, sizeof r.reason, "%s", reason);
    }
    CW_LOG("[WIFI] test '%s' -> %s %s\n", ssid, r.ok ? "OK" : "FAIL", r.ok ? r.ip : r.reason);

    // Unsaved credentials: go back to the stored network (or stay off if none).
    if (touched && !(same && r.ok)) {
        if (config_has_wifi(cfg)) wifi_connect(cfg);
        else WiFi.disconnect(true);
    }
    Lock l;
    s_test_res = r;
    s_test_running = false;
    s_test_done = true;
    return touched;
}

static void net_task(void *) {
    CwConfig cfg;
    { Lock l; cfg = s_cfg; }
    uint32_t last_prices = 0, last_charts = 0, last_balances = 0, last_wifi_try = 0, last_slow = 0;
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
                for (auto &as : s_state.assets) { memset(as.wallets, 0, sizeof as.wallets); as.balance = 0; as.staked = 0; }
                publish();
            }
            if (wifi_changed && config_has_wifi(cfg)) { wifi_connect(cfg); last_wifi_try = millis(); }
            if (strcmp(old.tz, cfg.tz)) configTzTime(cfg.tz, "pool.ntp.org");
            if (old.currency != cfg.currency) { Lock l; s_state.fx_ok = false; publish(); }  // show USD until the new rate arrives
            if (old.currency2 != cfg.currency2) { Lock l; s_state.fx2_ok = false; publish(); }  // hide until the new rate arrives
            s_refresh = true;
        }

        if (run_wifi_test(cfg)) last_wifi_try = millis();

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

        bool batt = s_on_battery;
        uint32_t price_every = config_price_every_ms(cfg, batt);
        uint32_t bal_every = config_balance_every_ms(cfg, batt);
        bool force = s_refresh;
        s_refresh = false;

        if (force || first_round || now - last_prices >= price_every) {
            last_prices = millis();  // the period runs from round start, so a slow round doesn't stretch it
            { Lock l; s_state.next_prices_ms = last_prices + price_every; publish(); }  // not `fetching`: too frequent
            round_prices(cfg);
            bool slow = force || first_round || last_prices - last_slow >= SLOW_EVERY_MS;
            if (slow) round_fx(cfg);
            { Lock l; save_prices(cfg.currency, cfg.currency2); }
            if (slow && !first_round) round_charts(cfg.tls_verify, true);  // first round fetches all charts below
            if (slow) last_slow = last_prices;
        }
        if (config_total_wallets(cfg) > 0 && (force || first_round || now - last_balances >= bal_every)) {
            { Lock l; s_state.fetching = true; publish(); }
            round_balances(cfg);
            last_balances = millis();
            { Lock l; s_state.next_balances_ms = last_balances + bal_every; publish(); }
        }
        if (first_round || now - last_charts >= CHART_EVERY_MS) {
            round_charts(cfg.tls_verify, false);
            last_charts = millis();
        }
        first_round = false;
        {
            Lock l;
            s_state.next_balances_ms = last_balances + bal_every;
            s_state.next_prices_ms = last_prices + price_every;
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
    restore_prices();
    s_state.phase = config_has_wifi(cfg) ? NET_CONNECTING : NET_NO_CONFIG;
    publish();
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
                     uint8_t r = info.wifi_sta_disconnected.reason;
                     s_disc_repeat = r == s_disc_reason && s_disc_repeat < 255 ? s_disc_repeat + 1 : 1;
                     s_disc_reason = r;
                 },
                 ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    // 12 KB stack: TLS handshakes (mbedTLS) are stack hungry.
    xTaskCreatePinnedToCore(net_task, "net", 12288, nullptr, 1, nullptr, 0);
}

void net_update_config(const CwConfig &cfg) {
    { Lock l; s_cfg = cfg; }
    s_cfg_dirty = true;
}

void net_request_refresh() { s_refresh = true; }

void net_set_on_battery(bool on_battery) {
    if (on_battery != s_on_battery) CW_LOG("[POWER] %s\n", on_battery ? "battery" : "USB");
    s_on_battery = on_battery;
}

bool net_on_battery() { return s_on_battery; }

void net_set_private(bool on) { s_private = on; }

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

bool net_wifi_test_start(int32_t id, const char *ssid, const char *pass) {
    Lock l;
    if (s_test_pending || s_test_running) return false;
    snprintf(s_test_ssid, sizeof s_test_ssid, "%s", ssid);
    snprintf(s_test_pass, sizeof s_test_pass, "%s", pass);
    s_test_id = id;
    s_test_done = false;
    s_test_pending = true;
    return true;
}

bool net_wifi_test_poll(WifiTestResult &out) {
    Lock l;
    if (!s_test_done) return false;
    s_test_done = false;
    out = s_test_res;
    return true;
}
