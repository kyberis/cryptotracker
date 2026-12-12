#include "lock_model.h"

namespace cw {

LockParams lock_params(int8_t threshold, bool on_battery) {
    return LockParams{threshold, 4, on_battery ? 60000u : 30000u, 5000u};
}

void ProximityLock::reset(uint32_t now_ms) {
    (void)now_ms;
    *this = ProximityLock();
}

void ProximityLock::sighting(uint32_t now_ms, int8_t rssi) {
    if (restart_avg_ || now_ms - last_sight_ > 10000) avg_ = (float)rssi;
    else avg_ += 0.3f * ((float)rssi - avg_);
    restart_avg_ = false;
    last_sight_ = now_ms;
    seen_ = true;
    if (pending_n_ == sizeof pending_ms_ / sizeof pending_ms_[0]) {  // keep the newest
        for (uint8_t i = 1; i < pending_n_; ++i) { pending_ms_[i - 1] = pending_ms_[i]; pending_avg_[i - 1] = pending_avg_[i]; }
        --pending_n_;
    }
    pending_ms_[pending_n_] = now_ms;
    pending_avg_[pending_n_++] = avg_;
}

bool ProximityLock::update(uint32_t now_ms, const LockParams &p) {
    for (uint8_t i = 0; i < pending_n_; ++i) {
        float a = pending_avg_[i];
        uint32_t t = pending_ms_[i];
        if ((int32_t)(now_ms - t) < 0) t = now_ms;  // stamped just after the caller read the clock
        if (a >= p.threshold) { last_good_ = t; has_good_ = true; }
        if (a >= p.threshold + p.hysteresis_db) {
            strong_[1] = strong_[0];
            strong_[0] = t;
            if (strong_n_ < 2) ++strong_n_;
        }
    }
    pending_n_ = 0;

    if (locked_) {
        if (strong_n_ == 2 && strong_[0] - strong_[1] <= p.unlock_window_ms &&
            now_ms - strong_[0] <= p.unlock_window_ms) {
            locked_ = false;
            last_good_ = now_ms;
        }
    } else if (!has_good_ || now_ms - last_good_ >= p.lock_after_ms) {
        locked_ = true;
        strong_n_ = 0;
        restart_avg_ = true;  // unlocking again needs two fresh strong sightings
    }
    return locked_;
}

int8_t ProximityLock::avg_rssi() const {
    if (!seen_) return 0;
    return (int8_t)(avg_ < 0 ? avg_ - 0.5f : avg_ + 0.5f);
}

}  // namespace cw
