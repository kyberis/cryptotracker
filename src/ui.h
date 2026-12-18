#pragma once
// LVGL 8 user interface. No Arduino dependencies: the same code runs on the
// device and in the host screenshot harness (test/render).
#include <lvgl.h>
#include "config_model.h"
#include "price_signal.h"
#include "state.h"

typedef uint32_t (*ui_clock_fn)();   // returns millis()

// Font size level 0..2 (small/normal/large); call before ui_init().
void ui_set_font_size(uint8_t level);
// Chart ranges (ChartRange) to start with, and a callback when the user picks another one;
// call before ui_init(). Defaults: 24H on both the dashboard and the detail view.
void ui_set_ranges(uint8_t dash, uint8_t detail, void (*on_change)(uint8_t dash, uint8_t detail));
void ui_init(ui_clock_fn now_ms);
// Re-render everything from a fresh snapshot (call when version changes).
void ui_render(const PortfolioState &s, const CwConfig &cfg);
// Once per second: clock + "updated N min ago" footers.
void ui_tick();
void ui_set_battery(int pct, bool charging, bool on_battery);
void ui_set_refresh_cb(void (*cb)());
// Setup screen when the device has no Wi-Fi/wallets yet.
void ui_show_setup(bool show, const char *device_id);
// Boot splash (logo + spinner). Shown by ui_init(); hide it once there is something to show.
void ui_show_splash(bool show);
// Full-screen pulsing red alert for a price drop of `drop_pct` below the high of the last
// `window_h` hours (tap to dismiss; hides after `ms`).
// Full-screen pulsing alert: red "CAIDA" when pct < 0 (drop below the window high), green "SUBA"
// when pct > 0 (rise above the window low). Tap or `ms` dismisses it.
void ui_show_price_alert(cw::Asset a, double pct, uint8_t window_h, uint32_t ms);
// Subtle one-shot flash on a price update: the asset's dashboard tile (and the detail price
// if that asset is shown) tints green (up), orange (down) or red (big drop) and fades out.
void ui_flash_price(cw::Asset a, cw::PriceMove m);
// Proximity lock screen (padlock, "Bloqueado"), above every view and swallowing touches;
// with show_prices it also lists the three market prices and their 24 h change.
void ui_show_lock(bool locked, bool show_prices);
void ui_toast(const char *msg);
// Programmatic navigation (used by the screenshot harness).
void ui_goto_page(int page);

// Smoothness test, run on the device (serial "ui_bench"). Times in ms; fps while the drop alert
// pulses. Leaves the UI as it found it (page, no alert).
struct UiBench {
    uint32_t full_avg_ms, full_max_ms;  // whole-screen redraw (render + send to the panel)
    uint32_t page_ms[4];                // turning to each page: home, detail, allocation, market
    uint32_t alert_fps, alert_frame_max_ms, alert_close_ms;
};
void ui_bench(UiBench &b);
void ui_select_asset(cw::Asset a);
