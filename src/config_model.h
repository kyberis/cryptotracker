#pragma once
// Device configuration and its JSON wire format (shared with the configurator
// app over USB serial). Pure code: no Arduino deps, unit-tested on the host.
#include <ArduinoJson.h>
#include <stdint.h>
#include "parse.h"

#define CW_MAX_WALLETS 4   // per asset
#define CW_CURRENCY2_OFF 255
#define CW_ADDR_LEN 96
#define CW_LABEL_LEN 24
#define CW_URL_LEN 112
#define CW_DEFAULT_SOL_RPC "https://solana-rpc.publicnode.com"

struct CwWallet {
    char address[CW_ADDR_LEN];
    char label[CW_LABEL_LEN];
};

struct CwConfig {
    char wifi_ssid[33];
    char wifi_pass[65];
    CwWallet wallets[cw::ASSET_COUNT][CW_MAX_WALLETS];
    uint8_t wallet_count[cw::ASSET_COUNT];
    uint16_t balance_interval_min;  // how often on-chain balances are re-read on USB power (default 5)
    uint16_t price_interval_s;      // prices on USB power, seconds (10..600, default 10 = as often as practical)
    uint16_t battery_interval_min;  // on battery, prices and balances at most this often (1..60, default 5)
    uint16_t battery_screen_s;      // on battery the screen turns off this long after the last touch/button (0 = always on, 5..600, default 15)
    uint8_t brightness;             // 8..255
    uint8_t rotation;               // 0..3 (LilyGo rotation index)
    uint8_t currency;               // cw::Fiat shown on screen (default USD)
    uint8_t currency2;              // cw::Fiat shown small next to the total (default EUR), CW_CURRENCY2_OFF = hidden
    uint8_t font_size;              // 0 small, 1 normal (default), 2 large
    uint8_t alert_drop_pct;         // red on-screen alert when a held coin falls N% below its high over the
                                    // last alert_window_h hours (0 = off, default 5)
    uint8_t alert_window_h;         // 1, 2, 4, 6 (default), 12 or 24 (shared by both alerts)
    uint8_t alert_rise_pct;         // green on-screen alert when a held coin rises N% above its low over the
                                    // same window (0 = off, default 5)
    bool flash_enabled;             // subtle tile flash on each price update (default on)
    float flash_red_pct;            // a single update falling this % or more flashes red (0.1..10, default 0.5)
    bool lock_enabled;              // hide the portfolio while the paired iPhone is away (default off)
    int8_t lock_rssi;               // dBm the averaged iPhone signal must reach to count as near (-100..-60, default -85 ~10 m)
    bool lock_show_prices;          // lock screen lists market prices (default on)
    char tz[48];                    // POSIX TZ string for the clock
    bool tls_verify;                // verify HTTPS certificates (default on)
    char btc_api[CW_URL_LEN];       // esplora-compatible base URL
    char eth_rpc[CW_URL_LEN];       // Ethereum JSON-RPC URL
    char sol_rpc[CW_URL_LEN];       // Solana JSON-RPC URL
};

void config_defaults(CwConfig &c);
bool config_has_wifi(const CwConfig &c);
int config_total_wallets(const CwConfig &c);
// True when a setting that defines the price-drop alert (threshold or window) differs.
bool config_alert_changed(const CwConfig &a, const CwConfig &b);

// Refresh periods for the current power source. On battery prices follow
// battery_interval_min, and balances the longer of it and balance_interval_min.
uint32_t config_price_every_ms(const CwConfig &c, bool on_battery);
uint32_t config_balance_every_ms(const CwConfig &c, bool on_battery);
// On battery, the screen is off once nothing was touched or pressed for battery_screen_s (0 = never).
bool config_screen_off(const CwConfig &c, bool on_battery, uint32_t idle_ms);

// Apply a (partial) JSON update. Only keys present are changed. On any
// validation error nothing is modified and `err` explains the first problem.
bool config_apply_json(CwConfig &c, JsonVariantConst in, char *err, size_t err_len);

// Serialize. The Wi-Fi password is never echoed unless include_secrets.
void config_to_json(const CwConfig &c, JsonObject out, bool include_secrets);
