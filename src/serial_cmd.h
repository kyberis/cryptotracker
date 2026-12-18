#pragma once
#include "config_model.h"

// USB-serial protocol used by the configurator app.
//   request : one JSON object per line, e.g. {"id":3,"cmd":"get"}
//   response: one line "@CW " + JSON, e.g. @CW {"id":3,"ok":true,"config":{...}}
// Commands: hello, get, set {config}, status, refresh, scan, wifi_test {ssid,password}, test_alert {rise}, power_off,
//           reboot, factory_reset, key_enroll, key_status, key_forget, key_log {on}, ui_bench. wifi_test replies
//           when the test ends (up to ~60 s). While the proximity lock is engaged only hello, status
//           (cut down: no amounts or addresses), key_status, reboot, power_off and factory_reset work;
//           everything else answers {"ok":false,"error":"locked"}.
// Lines not starting with "@CW " are ordinary logs.
struct SerialHooks {
    CwConfig *cfg;
    void (*on_config_saved)(bool needs_reboot);
    void (*on_refresh)();
    void (*on_test_alert)(bool rise);  // show the price-drop (or rise) alert with sample values
    void (*on_power_off)();    // request deep sleep (done by the main loop after the reply is sent)
    bool (*is_locked)();       // proximity lock engaged
    int8_t (*key_rssi)();      // averaged iPhone signal, 0 = never seen
    void (*ui_bench)(JsonObject out);  // smoothness test (screen on, runs ~3 s)
};
void serial_cmd_init(const SerialHooks &h);
void serial_cmd_poll();
void serial_cmd_sample_heap();  // call often: tracks the smallest DMA-capable free block for status

// Serial output is shared by two cores; hold this around every print so log
// lines never split an "@CW" response line.
void serial_lock();
void serial_unlock();
#define CW_LOG(...) do { serial_lock(); Serial.printf(__VA_ARGS__); serial_unlock(); } while (0)
