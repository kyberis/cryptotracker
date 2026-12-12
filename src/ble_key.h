#pragma once
// Bluetooth key for the proximity lock: the owner's iPhone, recognised by its identity
// resolving key (IRK). Enrollment: the device briefly advertises as a BLE keyboard
// ("Crypto Leaf") so it shows up in iOS Settings -> Bluetooth; pairing hands over the
// IRK, which is kept in NVS (never sent over serial or logged). Afterwards a passive
// scan reports every advertisement from the iPhone's rotating addresses with its RSSI.
#include <stdint.h>

enum KeyEnroll : uint8_t { ENROLL_IDLE, ENROLL_WAITING, ENROLL_DONE, ENROLL_FAILED };

struct KeySighting {
    uint32_t ms;   // millis() when seen
    int8_t rssi;   // dBm
};

void ble_key_start();                    // setup(): init BLE, load the IRK, scan if paired
void ble_key_poll();                     // loop(): finishes enrollment, timeouts
bool ble_key_enroll_start(uint32_t ms);  // advertise for pairing for `ms`
KeyEnroll ble_key_enroll_state();
bool ble_key_paired();
void ble_key_forget();                   // erase the IRK and bonds, stop scanning
bool ble_key_pop(KeySighting &out);      // loop(): next sighting, false when none
bool ble_key_last(int8_t &rssi, uint32_t &age_ms);  // most recent sighting, false if never
void ble_key_set_battery(bool on_battery);           // slower scan duty on battery
void ble_key_set_log(bool on);           // "[KEY] rssi=" lines on serial (spike / debugging)
void ble_key_counters(uint32_t &adv, uint32_t &rpa, bool &scanning);  // diagnostics
