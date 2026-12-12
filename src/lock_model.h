#pragma once
// Proximity lock decision from BLE sightings of the owner's iPhone. Pure code,
// host-tested (test/test_lock). Times are millis() values compared with unsigned
// subtraction, so they survive the 49-day wrap.
#include <stdint.h>

namespace cw {

struct LockParams {
    int8_t threshold;           // dBm: averaged signal at or above this counts as "near"
    uint8_t hysteresis_db;      // unlocking needs threshold + this
    uint32_t lock_after_ms;     // lock when nothing near was seen for this long
    uint32_t unlock_window_ms;  // unlock on two strong sightings within this window
};

// 4 dB hysteresis, lock after 30 s on USB / 60 s on battery, unlock window 5 s.
LockParams lock_params(int8_t threshold, bool on_battery);

class ProximityLock {
   public:
    void reset(uint32_t now_ms);                         // locked, no history
    // Feeds an EMA (alpha 0.3) of the RSSI. The average restarts after a 10 s silence and on
    // locking, so an old near-the-desk average can't carry faint far-away sightings.
    void sighting(uint32_t now_ms, int8_t rssi);
    bool update(uint32_t now_ms, const LockParams &p);   // applies the rules, returns locked()
    bool locked() const { return locked_; }
    bool seen() const { return seen_; }
    int8_t avg_rssi() const;

   private:
    bool locked_ = true, seen_ = false, has_good_ = false, restart_avg_ = true;
    uint32_t last_sight_ = 0;
    float avg_ = 0;
    uint32_t last_good_ = 0;
    uint32_t strong_[2] = {0, 0};  // times of the last two strong sightings, newest first
    uint8_t strong_n_ = 0;
    // Sightings are classified when update() knows the threshold.
    uint32_t pending_ms_[8];
    float pending_avg_[8];
    uint8_t pending_n_ = 0;
};

}  // namespace cw
