#pragma once
// Snapshot of everything the UI shows. Written by the network task under a
// mutex, copied by the UI loop when `version` changes.
#include <stdint.h>
#include "config_model.h"
#include "parse.h"

#define CW_CHART_MAX 96

enum ChartRange : uint8_t { RANGE_1H = 0, RANGE_12H, RANGE_24H, RANGE_7D, RANGE_30D, RANGE_COUNT };

struct WalletState {
    double balance;       // in coin units
    bool ok;              // last fetch succeeded
    bool ever_ok;         // has a value (fetched now or restored from flash)
    char err[40];
    double staked;        // ETH only: liquid-staking tokens as ETH (already included in balance)
};

struct AssetState {
    WalletState wallets[CW_MAX_WALLETS];
    double balance;       // sum of wallets that have a value (ETH: includes staked)
    double staked;        // sum of wallets' staked part
    double price, change_pct, high24, low24;
    bool price_ok;
    double peak_win;      // highest price over the alert window (USD); valid when peak_ok
    double low_win;       // lowest price over the alert window (USD); valid when peak_ok
    bool peak_ok;         // window high/low came with the last price round
    float chart[RANGE_COUNT][CW_CHART_MAX];
    uint8_t chart_n[RANGE_COUNT];
};

enum NetPhase : uint8_t { NET_NO_CONFIG, NET_CONNECTING, NET_ONLINE, NET_OFFLINE };

struct PortfolioState {
    AssetState assets[cw::ASSET_COUNT];
    NetPhase phase;
    char ip[16];
    int8_t rssi;
    uint32_t balances_at_ms;   // millis() of last balance round (0 = never)
    uint32_t prices_at_ms;
    double fx;                 // display currency per USD (valid when fx_ok)
    bool fx_ok;
    double fx2;                // second currency (cfg.currency2) per USD (valid when fx2_ok)
    bool fx2_ok;
    uint32_t next_balances_ms; // millis() when the next balance round is due
    uint32_t next_prices_ms;   // millis() when the next price round is due (0 = unknown)
    bool fetching;
    uint32_t version;
};

double portfolio_total(const PortfolioState &s);
double portfolio_total_prev24(const PortfolioState &s);  // value 24h ago at current balances
double asset_value(const PortfolioState &s, cw::Asset a);
