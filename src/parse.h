#pragma once
// Pure parsing / formatting helpers. No Arduino or LVGL dependencies so they
// can be unit-tested on the host (`pio test -e native`).
#include <stddef.h>
#include <stdint.h>

namespace cw {

enum Asset : uint8_t { BTC = 0, ETH = 1, SOL = 2, ASSET_COUNT = 3 };

const char *asset_symbol(Asset a);   // "BTC"
const char *asset_name(Asset a);     // "Bitcoin"
const char *asset_pair(Asset a);     // "BTCUSDT"

// ── Address validation (format level; the configurator also checks checksums
//    and does a live balance lookup before saving) ──────────────────────────
bool is_valid_btc_address(const char *s);
bool is_valid_eth_address(const char *s);
bool is_valid_sol_address(const char *s);
bool is_valid_address(Asset a, const char *s);

// ── API response parsers ────────────────────────────────────────────────────
// "0x1bc16d674ec80000" (wei, arbitrary length) -> 2.0 (ETH)
bool parse_hex_wei_to_eth(const char *hex, double &eth);
// Ethereum JSON-RPC eth_getBalance response -> ETH
bool parse_eth_rpc_balance(const char *json, double &eth);
// mempool.space / esplora /api/address/<addr> -> BTC (confirmed + mempool)
bool parse_esplora_balance(const char *json, double &btc);
// Solana JSON-RPC getBalance response -> SOL
bool parse_solana_balance(const char *json, double &sol);
// Binance /api/v3/klines -> close prices (oldest first). Returns count.
int parse_kline_closes(const char *json, float *out, int max_out);
// Binance /api/v3/ticker/24hr?symbols=[...] -> price/change/high/low per asset.
struct Ticker { double price, change_pct, high, low; bool ok; };
bool parse_tickers(const char *json, Ticker out[ASSET_COUNT]);

// ── Formatting ──────────────────────────────────────────────────────────────
// 58745.123 -> "$58,745.12"  (decimals 0..2)
void fmt_usd(double v, int decimals, char *buf, size_t n);
// 0.85 -> "0.85", 0.00012345 -> "0.00012345", 1234.5 -> "1,234.5"
void fmt_amount(double v, char *buf, size_t n);
// -1.454 -> "-1.45%", 2 -> "+2.00%"
void fmt_pct(double v, char *buf, size_t n);
// "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh" -> "bc1qxy…0wlh"
void shorten_address(const char *addr, char *buf, size_t n);

}  // namespace cw
