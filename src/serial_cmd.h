#pragma once
#include "config_model.h"

// USB-serial protocol used by the configurator app.
//   request : one JSON object per line, e.g. {"id":3,"cmd":"get"}
//   response: one line "@CW " + JSON, e.g. @CW {"id":3,"ok":true,"config":{...}}
// Commands: hello, get, set {config}, status, refresh, scan, wifi_test {ssid,password}, test_alert, power_off,
//           reboot, factory_reset. wifi_test replies when the test ends (up to ~60 s).
// Lines not starting with "@CW " are ordinary logs.
struct SerialHooks {
    CwConfig *cfg;
    void (*on_config_saved)(bool needs_reboot);
    void (*on_refresh)();
    void (*on_test_alert)();   // show the price-drop alert with sample values
    void (*on_power_off)();    // request deep sleep (done by the main loop after the reply is sent)
};
void serial_cmd_init(const SerialHooks &h);
void serial_cmd_poll();

// Serial output is shared by two cores; hold this around every print so log
// lines never split an "@CW" response line.
void serial_lock();
void serial_unlock();
#define CW_LOG(...) do { serial_lock(); Serial.printf(__VA_ARGS__); serial_unlock(); } while (0)
