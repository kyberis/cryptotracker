#include "parse.h"

#include <ArduinoJson.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

namespace cw {

static const char *SYM[] = {"BTC", "ETH", "SOL"};
static const char *NAME[] = {"Bitcoin", "Ethereum", "Solana"};
static const char *PAIR[] = {"BTCUSDT", "ETHUSDT", "SOLUSDT"};

const char *asset_symbol(Asset a) { return a < ASSET_COUNT ? SYM[a] : "?"; }
const char *asset_name(Asset a) { return a < ASSET_COUNT ? NAME[a] : "?"; }
const char *asset_pair(Asset a) { return a < ASSET_COUNT ? PAIR[a] : "?"; }

// ── Address validation ──────────────────────────────────────────────────────
static const char *B58 = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
static const char *BECH32 = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

static bool all_in(const char *s, const char *set) {
    for (; *s; ++s)
        if (!strchr(set, *s)) return false;
    return true;
}

bool is_valid_btc_address(const char *s) {
    if (!s) return false;
    size_t n = strlen(s);
    if (n >= 14 && n <= 74 && strncmp(s, "bc1", 3) == 0) return all_in(s + 3, BECH32);
    if (n >= 26 && n <= 35 && (s[0] == '1' || s[0] == '3')) return all_in(s, B58);
    return false;
}

bool is_valid_eth_address(const char *s) {
    if (!s || strlen(s) != 42 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;
    return all_in(s + 2, "0123456789abcdefABCDEF");
}

bool is_valid_sol_address(const char *s) {
    if (!s) return false;
    size_t n = strlen(s);
    return n >= 32 && n <= 44 && all_in(s, B58);
}

bool is_valid_address(Asset a, const char *s) {
    switch (a) {
        case BTC: return is_valid_btc_address(s);
        case ETH: return is_valid_eth_address(s);
        case SOL: return is_valid_sol_address(s);
        default: return false;
    }
}

// ── Parsers ─────────────────────────────────────────────────────────────────
bool parse_hex_wei_to_eth(const char *hex, double &eth) {
    if (!hex || hex[0] != '0' || (hex[1] != 'x' && hex[1] != 'X')) return false;
    const char *p = hex + 2;
    if (!*p) return false;
    double wei = 0;  // wei may exceed 2^64, so accumulate as double
    for (; *p; ++p) {
        int d;
        if (*p >= '0' && *p <= '9') d = *p - '0';
        else if (*p >= 'a' && *p <= 'f') d = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') d = *p - 'A' + 10;
        else return false;
        wei = wei * 16.0 + d;
    }
    eth = wei / 1e18;
    return true;
}

bool parse_eth_rpc_balance(const char *json, double &eth) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) return false;
    const char *r = doc["result"];
    return r && parse_hex_wei_to_eth(r, eth);
}

bool parse_eth_batch(const char *json, double *out, bool *ok, int n) {
    for (int i = 0; i < n; ++i) { out[i] = 0; ok[i] = false; }
    JsonDocument doc;
    if (deserializeJson(doc, json) || !doc.is<JsonArray>()) return false;
    for (JsonObject o : doc.as<JsonArray>()) {
        int id = o["id"] | 0;
        const char *r = o["result"];
        if (id < 1 || id > n || !r) continue;
        if (!strcmp(r, "0x")) { out[id - 1] = 0; ok[id - 1] = true; continue; }  // no code at address
        char word[67];  // multi-value returns: use only the first ABI word (0x + 64 hex)
        snprintf(word, sizeof word, "%s", r);
        ok[id - 1] = parse_hex_wei_to_eth(word, out[id - 1]);
    }
    return true;
}

bool parse_esplora_balance(const char *json, double &btc) {
    JsonDocument filter;
    filter["chain_stats"]["funded_txo_sum"] = true;
    filter["chain_stats"]["spent_txo_sum"] = true;
    filter["mempool_stats"]["funded_txo_sum"] = true;
    filter["mempool_stats"]["spent_txo_sum"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, json, DeserializationOption::Filter(filter))) return false;
    JsonObject cs = doc["chain_stats"];
    if (cs.isNull() || !cs["funded_txo_sum"].is<double>()) return false;
    double sats = cs["funded_txo_sum"].as<double>() - cs["spent_txo_sum"].as<double>();
    JsonObject ms = doc["mempool_stats"];
    if (!ms.isNull()) sats += ms["funded_txo_sum"].as<double>() - ms["spent_txo_sum"].as<double>();
    btc = sats / 1e8;
    return true;
}

bool parse_solana_balance(const char *json, double &sol) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) return false;
    JsonVariant v = doc["result"]["value"];
    if (!v.is<double>()) return false;
    sol = v.as<double>() / 1e9;
    return true;
}

// Klines: [[openTime,"open","high","low","close",...],[...]]. Hand-rolled scan
// so a 90-candle response never needs a full JSON DOM.
int parse_kline_closes(const char *json, float *out, int max_out) {
    if (!json) return 0;
    int count = 0, depth = 0, field = 0;
    bool in_str = false;
    const char *field_start = nullptr;
    for (const char *p = json; *p && count < max_out; ++p) {
        char c = *p;
        if (in_str) {
            if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; if (depth == 2 && field == 4) field_start = p + 1; continue; }
        if (c == '[') { depth++; if (depth == 2) field = 0; continue; }
        if (c == ']') {
            if (depth == 2 && field_start) { out[count++] = (float)atof(field_start); field_start = nullptr; }
            depth--;
            continue;
        }
        if (c == ',' && depth == 2) {
            if (field == 4 && field_start) { out[count++] = (float)atof(field_start); field_start = nullptr; }
            field++;
            if (field == 4) field_start = nullptr;  // value may be quoted (Binance) or bare
            continue;
        }
        if (depth == 2 && field == 4 && !field_start && c != ' ') field_start = p;
    }
    return count;
}

bool parse_tickers(const char *json, Ticker out[ASSET_COUNT]) {
    for (int i = 0; i < ASSET_COUNT; ++i) out[i] = {0, 0, 0, 0, false};
    JsonDocument filter;
    filter[0]["symbol"] = true;
    filter[0]["lastPrice"] = true;
    filter[0]["priceChangePercent"] = true;
    filter[0]["highPrice"] = true;
    filter[0]["lowPrice"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, json, DeserializationOption::Filter(filter))) return false;
    if (!doc.is<JsonArray>()) return false;
    bool any = false;
    for (JsonObject t : doc.as<JsonArray>()) {
        const char *sym = t["symbol"];
        if (!sym) continue;
        for (int i = 0; i < ASSET_COUNT; ++i) {
            if (strcmp(sym, PAIR[i]) != 0) continue;
            out[i].price = atof(t["lastPrice"] | "0");
            out[i].change_pct = atof(t["priceChangePercent"] | "0");
            out[i].high = atof(t["highPrice"] | "0");
            out[i].low = atof(t["lowPrice"] | "0");
            out[i].ok = out[i].price > 0;
            any |= out[i].ok;
        }
    }
    return any;
}

// ── Formatting ──────────────────────────────────────────────────────────────
static void group_thousands(const char *digits, char *buf, size_t n) {
    size_t len = strlen(digits), o = 0;
    for (size_t i = 0; i < len && o + 1 < n; ++i) {
        if (i > 0 && (len - i) % 3 == 0 && o + 2 < n) buf[o++] = ',';
        buf[o++] = digits[i];
    }
    buf[o] = 0;
}

void fmt_money(double v, int decimals, const char *prefix, char *buf, size_t n) {
    bool neg = v < 0;
    double a = fabs(v);
    if (a >= 1e7) {
        const char *suf = a >= 1e9 ? "B" : "M";
        double d = a >= 1e9 ? a / 1e9 : a / 1e6;
        int dp = d >= 100 ? 0 : d >= 10 ? 1 : 2;  // keep the width ~constant
        snprintf(buf, n, "%s%s%.*f%s", neg ? "-" : "", prefix, dp, d, suf);
        return;
    }
    if (decimals < 0) decimals = 0;
    if (decimals > 2) decimals = 2;
    double scale = decimals == 2 ? 100.0 : decimals == 1 ? 10.0 : 1.0;
    unsigned long long cents = (unsigned long long)llround(a * scale);
    unsigned long long whole = cents / (unsigned long long)scale;
    unsigned frac = (unsigned)(cents % (unsigned long long)scale);
    char digits[32], grouped[40];
    snprintf(digits, sizeof digits, "%llu", whole);
    group_thousands(digits, grouped, sizeof grouped);
    if (decimals == 0) snprintf(buf, n, "%s%s%s", neg ? "-" : "", prefix, grouped);
    else snprintf(buf, n, "%s%s%s.%0*u", neg ? "-" : "", prefix, grouped, decimals, frac);
}

void fmt_usd(double v, int decimals, char *buf, size_t n) { fmt_money(v, decimals, "$", buf, n); }

static const char *FIAT_CODE[FIAT_COUNT] = {"USD", "EUR", "GBP", "ARS", "BRL", "MXN", "COP"};
static const char *FIAT_PREFIX[FIAT_COUNT] = {"$", "EUR ", "GBP ", "ARS ", "R$", "MXN ", "COP "};
const char *fiat_code(Fiat f) { return f < FIAT_COUNT ? FIAT_CODE[f] : "USD"; }
const char *fiat_prefix(Fiat f) { return f < FIAT_COUNT ? FIAT_PREFIX[f] : "$"; }
const char *fiat_fx_symbol(Fiat f, bool &inverse) {
    inverse = f == EUR || f == GBP;
    switch (f) {
        case EUR: return "EURUSDT";
        case GBP: return "GBPUSDT";
        case ARS: return "USDTARS";
        case BRL: return "USDTBRL";
        case MXN: return "USDTMXN";
        case COP: return "USDTCOP";
        default: return nullptr;
    }
}
bool fiat_from_code(const char *code, Fiat &out) {
    for (int i = 0; i < FIAT_COUNT; ++i)
        if (code && !strcmp(code, FIAT_CODE[i])) { out = (Fiat)i; return true; }
    return false;
}

bool parse_binance_price(const char *json, double &price) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) return false;
    const char *p = doc["price"];
    if (!p) return false;
    price = atof(p);
    return price > 0;
}

void fmt_amount(double v, char *buf, size_t n) {
    char tmp[40];
    double a = fabs(v);
    int dec = a >= 1000 ? 2 : a >= 1 ? 4 : 8;
    snprintf(tmp, sizeof tmp, "%.*f", dec, a);
    // trim trailing zeros
    char *dot = strchr(tmp, '.');
    if (dot) {
        char *e = tmp + strlen(tmp) - 1;
        while (e > dot && *e == '0') *e-- = 0;
        if (e == dot) *e = 0;
    }
    char intpart[32], grouped[40];
    dot = strchr(tmp, '.');
    size_t il = dot ? (size_t)(dot - tmp) : strlen(tmp);
    memcpy(intpart, tmp, il);
    intpart[il] = 0;
    group_thousands(intpart, grouped, sizeof grouped);
    snprintf(buf, n, "%s%s%s", v < 0 ? "-" : "", grouped, dot ? dot : "");
}

void fmt_pct(double v, char *buf, size_t n) { snprintf(buf, n, "%+.2f%%", v); }

void shorten_address(const char *addr, char *buf, size_t n) {
    size_t len = addr ? strlen(addr) : 0;
    if (len <= 12) { snprintf(buf, n, "%s", addr ? addr : ""); return; }
    snprintf(buf, n, "%.6s...%s", addr, addr + len - 4);
}

void fmt_countdown(int32_t ms_left, char *buf, size_t n) {
    if (ms_left <= 0) { snprintf(buf, n, "..."); return; }
    int32_t s = (ms_left + 999) / 1000;
    snprintf(buf, n, "%d:%02d", (int)(s / 60), (int)(s % 60));
}

}  // namespace cw
