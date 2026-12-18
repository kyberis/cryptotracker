#include "price_signal.h"

#include <stdio.h>

namespace cw {

PriceMove classify_move(double prev, double now, double big_drop_pct) {
    if (prev <= 0 || now <= 0 || now == prev) return MOVE_NONE;
    if (now > prev) return MOVE_UP;
    return (now / prev - 1) * 100 <= -big_drop_pct + 1e-9 ? MOVE_BIG_DOWN : MOVE_DOWN;
}

double drop_from_peak_pct(double peak, double price) {
    if (peak <= 0 || price <= 0) return 0;
    double d = (price / peak - 1) * 100;
    return d < 0 ? d : 0;
}

double rise_from_low_pct(double low, double price) {
    if (low <= 0 || price <= 0) return 0;
    double r = (price / low - 1) * 100;
    return r > 0 ? r : 0;
}

int8_t next_alert_level(int8_t level, double drop_pct, double step) {
    if (step <= 0 || drop_pct > -(step - 1)) return 0;
    int8_t lvl = (int8_t)(-drop_pct / step + 1e-9);
    return lvl > level ? lvl : level;
}

void fmt_window_size(uint8_t hours, char *buf, size_t n) {
    if (hours >= 24) snprintf(buf, n, "1d");
    else snprintf(buf, n, "%uh", (unsigned)hours);
}

bool flash_due(uint32_t base_ms, uint32_t now_ms) { return now_ms - base_ms >= 58000u; }

}  // namespace cw
