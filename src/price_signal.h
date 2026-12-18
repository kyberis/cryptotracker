#pragma once
// Pure price-signal helpers: how a price moved between two updates (for the tile
// flash) and how far it sits below its rolling-window high (for the drop alert).
// No Arduino or LVGL dependencies, host-tested in test/test_signal.
#include <stddef.h>
#include <stdint.h>

namespace cw {

enum PriceMove : uint8_t { MOVE_NONE, MOVE_UP, MOVE_DOWN, MOVE_BIG_DOWN };

// prev/now are consecutive network prices. NONE when either is unknown (<= 0) or
// unchanged; BIG_DOWN when the fall is big_drop_pct % or more.
PriceMove classify_move(double prev, double now, double big_drop_pct);

// (price / peak - 1) * 100, never above 0. 0 when peak or price is unknown (<= 0).
double drop_from_peak_pct(double peak, double price);

// (price / low - 1) * 100, never below 0. 0 when low or price is unknown (<= 0).
// Levels: next_alert_level(level, -rise, step).
double rise_from_low_pct(double low, double price);

// Alert level after a new drop reading: 1 = -N%, 2 = -2N%... Re-arms (0) once the
// drop is above -(N-1)%. The caller alerts when the result exceeds `level`.
int8_t next_alert_level(int8_t level, double drop_pct, double step);

// The tile flash compares against the price of about a minute ago, so fast refreshes
// don't flash every few seconds: true once ~60 s (58 s, for round jitter) have passed
// since the baseline update. Safe across millis() wrap.
bool flash_due(uint32_t base_ms, uint32_t now_ms);

// Binance rolling-window size: 6 -> "6h", 24 -> "1d".
void fmt_window_size(uint8_t hours, char *buf, size_t n);

}  // namespace cw
