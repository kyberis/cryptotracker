#pragma once
#include "config_model.h"
#include "state.h"

// Background network task (core 0): Wi-Fi, prices every `price_interval_s` on USB
// power (default 10 s) or `battery_interval_min` on battery (default 5 min), charts
// every 15 min, on-chain balances every `balance_interval_min` (default 5 min).
void net_start(const CwConfig &cfg);
void net_update_config(const CwConfig &cfg);   // after the configurator saved
void net_request_refresh();                     // balances + prices now
void net_set_on_battery(bool on_battery);       // slower refresh while not on USB power
bool net_on_battery();
void net_set_private(bool on);                  // lock engaged: logs omit addresses and amounts
bool net_snapshot(PortfolioState &out, uint32_t known_version);  // true if newer
void net_snapshot_force(PortfolioState &out);

// Wi-Fi credential test (configurator "Probar conexión"). Runs on the net task,
// does not save anything, and reconnects to the stored network afterwards.
struct WifiTestResult {
    int32_t id;          // request id to echo back
    bool ok;             // associated and got an IP
    bool internet;       // DNS lookup of a price API host worked
    int8_t rssi;
    char ip[16];
    char reason[12];     // on failure: "no_ap", "auth", "timeout"
};
bool net_wifi_test_start(int32_t id, const char *ssid, const char *pass);  // false if one is running
bool net_wifi_test_poll(WifiTestResult &out);                              // true once, when finished
