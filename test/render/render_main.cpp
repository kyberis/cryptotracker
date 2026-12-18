// Host screenshot harness: renders the real UI (src/ui.cpp) with LVGL 8.4 into
// a framebuffer and writes a raw RGB888 file. Usage: render W H scenario out.rgb
#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "../../src/ui.h"
#include "fixture.h"

static int W, H;
static std::vector<uint8_t> fb;

static void flush(lv_disp_drv_t *d, const lv_area_t *a, lv_color_t *c) {
    for (int y = a->y1; y <= a->y2; ++y)
        for (int x = a->x1; x <= a->x2; ++x, ++c) {
            uint32_t v = lv_color_to32(*c);
            uint8_t *p = &fb[(y * W + x) * 3];
            p[0] = (v >> 16) & 0xff; p[1] = (v >> 8) & 0xff; p[2] = v & 0xff;
        }
    lv_disp_flush_ready(d);
}

static uint32_t s_clock = 1000000;
static uint32_t now_ms() { return s_clock; }

// Fake touch: a queue of taps fed to LVGL as press/release (for navigation scenes).
static lv_point_t s_tap_pt;
static int s_tap_phase = 0;  // >0: frames left pressed
static void touch_read(lv_indev_drv_t *, lv_indev_data_t *d) {
    d->point = s_tap_pt;
    d->state = s_tap_phase > 0 ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
    if (s_tap_phase > 0) --s_tap_phase;
}
static void pump(int frames) { for (int i = 0; i < frames; ++i) { lv_tick_inc(30); lv_timer_handler(); } }
static void tap(int x, int y) { s_tap_pt = {(lv_coord_t)x, (lv_coord_t)y}; s_tap_phase = 3; pump(8); }

static void load(AssetState &a, const double *tick, const float *r0, int n0, const float *r1, int n1, const float *r2, int n2) {
    a.price = tick[0]; a.change_pct = tick[1]; a.high24 = tick[2]; a.low24 = tick[3]; a.price_ok = true;
    // Fixture has 24H/7D/30D; 12H = last half of 24H, 1H = the 24H tail stretched (visual only).
    memcpy(a.chart[RANGE_24H], r0, n0 * 4); a.chart_n[RANGE_24H] = n0;
    memcpy(a.chart[RANGE_7D], r1, n1 * 4); a.chart_n[RANGE_7D] = n1;
    memcpy(a.chart[RANGE_30D], r2, n2 * 4); a.chart_n[RANGE_30D] = n2;
    memcpy(a.chart[RANGE_12H], r0 + n0 / 2, (n0 - n0 / 2) * 4); a.chart_n[RANGE_12H] = n0 - n0 / 2;
    for (int i = 0; i < 60; ++i) a.chart[RANGE_1H][i] = r0[n0 - 5 + i / 15] + (r0[n0 - 4 + i / 15 > n0 - 1 ? n0 - 1 : n0 - 4 + i / 15] - r0[n0 - 5 + i / 15]) * (i % 15) / 15.0f;
    a.chart_n[RANGE_1H] = 60;
}
#define N(x) (int)(sizeof(x) / sizeof(x[0]))

int main(int argc, char **argv) {
    if (argc < 5) return 1;
    W = atoi(argv[1]); H = atoi(argv[2]);
    const char *sc = argv[3];
    fb.assign(W * H * 3, 0);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);

    lv_init();
    static lv_disp_draw_buf_t db;
    static std::vector<lv_color_t> buf(W * H);
    lv_disp_draw_buf_init(&db, buf.data(), NULL, W * H);
    static lv_disp_drv_t drv;
    lv_disp_drv_init(&drv);
    drv.hor_res = W; drv.ver_res = H; drv.flush_cb = flush; drv.draw_buf = &db; drv.full_refresh = 1;
    if (getenv("CW_PARTIAL")) {  // like the device: partial refresh, even-aligned areas (LV_Helper)
        drv.full_refresh = 0;
        drv.rounder_cb = [](lv_disp_drv_t *, lv_area_t *a) {
            if (a->x1 & 1) a->x1--;
            if (!(a->x2 & 1)) a->x2++;
            if (a->y1 & 1) a->y1--;
            if (!(a->y2 & 1)) a->y2++;
        };
    }
    lv_disp_drv_register(&drv);
    static lv_indev_drv_t idrv;
    lv_indev_drv_init(&idrv);
    idrv.type = LV_INDEV_TYPE_POINTER;
    idrv.read_cb = touch_read;
    lv_indev_drv_register(&idrv);

    CwConfig cfg;
    config_defaults(cfg);
    strcpy(cfg.wifi_ssid, "casa");
    const char *btc[] = {"bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh", "bc1q9vza2e8x573nczrlzms0wvx3gsqjx7vavgkx0l"};
    strcpy(cfg.wallets[0][0].address, btc[0]); strcpy(cfg.wallets[0][0].label, "Ledger");
    strcpy(cfg.wallets[0][1].address, btc[1]); strcpy(cfg.wallets[0][1].label, "Sparrow");
    cfg.wallet_count[0] = 2;
    strcpy(cfg.wallets[1][0].address, "0xde0B295669a9FD93d5F28D9Ec85E40f4cb697BAe"); strcpy(cfg.wallets[1][0].label, "MetaMask");
    cfg.wallet_count[1] = 1;
    strcpy(cfg.wallets[2][0].address, "9WzDXwBbmkg8ZTbNMqUxvQRAyrZzDsGYdLVL9zYtAWWM"); strcpy(cfg.wallets[2][0].label, "Phantom");
    cfg.wallet_count[2] = 1;

    static PortfolioState st;
    memset(&st, 0, sizeof st);
    load(st.assets[0], FX_BTC_TICK, FX_BTC_R0, N(FX_BTC_R0), FX_BTC_R1, N(FX_BTC_R1), FX_BTC_R2, N(FX_BTC_R2));
    load(st.assets[1], FX_ETH_TICK, FX_ETH_R0, N(FX_ETH_R0), FX_ETH_R1, N(FX_ETH_R1), FX_ETH_R2, N(FX_ETH_R2));
    load(st.assets[2], FX_SOL_TICK, FX_SOL_R0, N(FX_SOL_R0), FX_SOL_R1, N(FX_SOL_R1), FX_SOL_R2, N(FX_SOL_R2));
    double bal[3][2] = {{0.62, 0.23}, {8.5, 0}, {120, 0}};
    for (int a = 0; a < 3; ++a) {
        for (int i = 0; i < cfg.wallet_count[a]; ++i) {
            st.assets[a].wallets[i] = {bal[a][i], true, true, ""};
            st.assets[a].balance += bal[a][i];
        }
    }
    st.assets[1].staked = 3.2;  // sample ETH liquid staking (part of the 8.5)
    st.fx = 1; st.fx_ok = true;
    st.fx2 = 0.927; st.fx2_ok = true;  // EUR per USD (cfg.currency2 default)
    if (const char *cur = getenv("CW_CUR")) {  // e.g. CW_CUR=ARS:1759.2
        char code[8] = ""; double fx = 1;
        sscanf(cur, "%7[^:]:%lf", code, &fx);
        cw::Fiat f;
        if (cw::fiat_from_code(code, f)) { cfg.currency = f; st.fx = fx; }
    }
    st.phase = NET_ONLINE;
    st.balances_at_ms = now_ms() - 128000;
    st.next_balances_ms = st.balances_at_ms + 5 * 60000;
    st.next_prices_ms = now_ms() + 42000;
    st.prices_at_ms = now_ms() - 20000;

    if (const char *fs = getenv("CW_FONT")) ui_set_font_size((uint8_t)atoi(fs));  // 0..2
    ui_init(now_ms);
    if (const char *sh = getenv("CW_SHIFT")) {  // burn-in nudge as in main.cpp (shift 0..4)
        int shift = atoi(sh);
        lv_obj_set_style_translate_x(lv_scr_act(), shift - 2, 0);
        lv_obj_set_style_translate_y(lv_scr_act(), 2 - shift, 0);
    }
    ui_set_battery(78, false, true);

    if (strcmp(sc, "splash")) ui_show_splash(false);
    if (!strcmp(sc, "splash")) {
        ui_render(st, cfg);
    } else if (!strcmp(sc, "alert-timeout") || !strcmp(sc, "alert-tap")) {
        // The alert goes away (8 s timeout or a tap): the page under it must come back as it was.
        ui_render(st, cfg);
        pump(3);
        ui_show_price_alert(cw::SOL, -7.42, 6, 8000);
        pump(20);
        if (!strcmp(sc, "alert-tap")) tap(W / 2, H / 2);
        else { s_clock += 9000; ui_tick(); }
        pump(20);
    } else if (!strcmp(sc, "alert-rise")) {
        ui_render(st, cfg);
        ui_show_price_alert(cw::ETH, 6.31, 6, 8000);
    } else if (!strcmp(sc, "alert")) {
        ui_render(st, cfg);
        ui_show_price_alert(cw::SOL, -7.42, 6, 8000);
    } else if (!strcmp(sc, "flash")) {
        ui_render(st, cfg);
        ui_flash_price(cw::BTC, cw::MOVE_UP);
        ui_flash_price(cw::ETH, cw::MOVE_DOWN);
        ui_flash_price(cw::SOL, cw::MOVE_BIG_DOWN);
    } else if (!strcmp(sc, "lock") || !strcmp(sc, "lock-noprices")) {
        ui_render(st, cfg);
        ui_show_lock(true, !strcmp(sc, "lock"));
    } else if (!strcmp(sc, "setup")) {
        CwConfig empty; config_defaults(empty);
        PortfolioState e; memset(&e, 0, sizeof e); e.phase = NET_NO_CONFIG;
        ui_render(e, empty);
        ui_show_setup(true, "CW-3F9A");
    } else if (!strcmp(sc, "loading")) {
        PortfolioState e; memset(&e, 0, sizeof e); e.phase = NET_CONNECTING;
        ui_render(e, cfg);
    } else if (!strncmp(sc, "tapnav", 6)) {
        // Charts still loading: tap through pages, then the charts arrive. CW_TAPS="R,R,L" etc.
        static PortfolioState l;
        l = st;
        for (auto &a : l.assets) for (int r = 0; r < RANGE_COUNT; ++r) a.chart_n[r] = 0;
        ui_render(l, cfg);
        pump(3);
        const char *taps = getenv("CW_TAPS") ? getenv("CW_TAPS") : "R";
        for (const char *t = taps; *t; ++t) {
            if (*t == 'R') tap(W - 40, H / 2);
            else if (*t == 'L') tap(40, H / 2);
            else if (*t == 'C') { ui_render(st, cfg); pump(3); }  // charts arrive
        }
        if (!strcmp(sc, "tapnav-done")) ui_render(st, cfg);
    } else {
        ui_render(st, cfg);
        if (!strcmp(sc, "detail-btc")) { ui_select_asset(cw::BTC); ui_goto_page(1); }
        if (!strcmp(sc, "detail-eth")) { ui_select_asset(cw::ETH); ui_goto_page(1); }
        if (!strcmp(sc, "detail-sol")) { ui_select_asset(cw::SOL); ui_goto_page(1); }
        if (!strcmp(sc, "dist")) ui_goto_page(2);
        if (!strcmp(sc, "market")) ui_goto_page(3);
    }
    for (int i = 0; i < 5; ++i) { lv_tick_inc(50); lv_timer_handler(); }
    if (!getenv("CW_PARTIAL")) lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
    FILE *f = fopen(argv[4], "wb");
    fwrite(fb.data(), 1, fb.size(), f);
    fclose(f);
    return 0;
}
