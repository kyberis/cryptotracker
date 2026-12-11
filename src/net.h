#pragma once
#include "config_model.h"
#include "state.h"

// Background network task (core 0): Wi-Fi, prices every 60 s, charts every
// 15 min, on-chain balances every `balance_interval_min` (default 5 min).
void net_start(const CwConfig &cfg);
void net_update_config(const CwConfig &cfg);   // after the configurator saved
void net_request_refresh();                     // balances + prices now
bool net_snapshot(PortfolioState &out, uint32_t known_version);  // true if newer
void net_snapshot_force(PortfolioState &out);
