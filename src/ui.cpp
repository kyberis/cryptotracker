#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

using namespace cw;

// ── palette (AMOLED: true black background = pixels off) ───────────────────
#define C_BG 0x000000
#define C_CARD 0x0f141c
#define C_CARD2 0x1b2330
#define C_LINE 0x232c3a
#define C_TX 0xf1f5f9
#define C_TX2 0x94a3b8
#define C_DIM 0x5b6676
#define C_UP 0x34d399
#define C_DN 0xf87171
static const uint32_t ASSET_COL[ASSET_COUNT] = {0xf7931a, 0x7b8ff0, 0x14f195};
static const char *ASSET_GLYPH[ASSET_COUNT] = {"B", "E", "S"};

static ui_clock_fn s_now;
static void (*s_refresh_cb)() = nullptr;
static bool s_landscape = true;
static lv_coord_t W, H;

static PortfolioState s_st;
static CwConfig s_cfg;
static bool s_have_state = false;
static ChartRange s_dash_range = RANGE_24H, s_det_range = RANGE_24H;  // default 24H; the last choice is restored
static void (*s_range_cb)(uint8_t dash, uint8_t detail);
static Asset s_det_asset = BTC;

// ── widgets ─────────────────────────────────────────────────────────────────
struct Header { lv_obj_t *title, *status, *batt; };
#define PAGE_COUNT 4  // home, detail, allocation, market
static Header s_hdr[PAGE_COUNT];
static lv_obj_t *s_tv, *s_footer[PAGE_COUNT];

// dashboard
static lv_obj_t *d_total_title, *d_next, *d_total, *d_total2, *d_pill, *d_pill_lbl, *d_chart, *d_max, *d_min, *d_alloc[ASSET_COUNT], *d_range;
static lv_chart_series_t *d_ser;
struct Tile { lv_obj_t *card, *pct, *value, *amount, *chg; };
static Tile d_tiles[ASSET_COUNT];
// detail
static lv_obj_t *t_icon, *t_icon_lbl, *t_value, *t_amount, *t_price, *t_pill, *t_pill_lbl, *t_chart, *t_max, *t_min,
    *t_hilo, *t_sel, *t_range;
static lv_chart_series_t *t_ser;
// distribution
static lv_obj_t *p_arc[ASSET_COUNT], *p_total, *p_total_chg, *p_leg_name[ASSET_COUNT], *p_leg_pct[ASSET_COUNT],
    *p_leg_val[ASSET_COUNT], *p_wallet_lbl[ASSET_COUNT];
// overlays
static lv_obj_t *s_setup, *s_setup_id, *s_toast, *s_splash, *s_alert, *s_alert_coin, *s_alert_pct, *s_alert_price;
static lv_obj_t *s_lock, *s_lock_prices, *s_lock_row[ASSET_COUNT];
static uint32_t s_alert_until = 0;
static uint32_t s_toast_until = 0;
static int s_batt_pct = -1;
static bool s_batt_chg = false, s_batt_onbat = false;

// ── small helpers ───────────────────────────────────────────────────────────
// Font size preference: every nominal size below goes through FS(), which shifts it
// by s_font_delta px and clamps to the Montserrat sizes compiled in (12..48, even).
static int s_font_delta = 0;

static const lv_font_t *FS(int px) {
    px += s_font_delta;
    if (px < 12) px = 12;
    if (px > 48) px = 48;
    switch (px & ~1) {
        case 12: return &lv_font_montserrat_12;
        case 14: return &lv_font_montserrat_14;
        case 16: return &lv_font_montserrat_16;
        case 18: return &lv_font_montserrat_18;
        case 20: return &lv_font_montserrat_20;
        case 22: return &lv_font_montserrat_22;
        case 24: return &lv_font_montserrat_24;
        case 26: return &lv_font_montserrat_26;
        case 28: return &lv_font_montserrat_28;
        case 30: return &lv_font_montserrat_30;
        case 32: return &lv_font_montserrat_32;
        case 34: return &lv_font_montserrat_34;
        case 36: return &lv_font_montserrat_36;
        case 38: return &lv_font_montserrat_38;
        case 40: return &lv_font_montserrat_40;
        case 42: return &lv_font_montserrat_42;
        case 44: return &lv_font_montserrat_44;
        case 46: return &lv_font_montserrat_46;
        default: return &lv_font_montserrat_48;
    }
}

// Money in the display currency. Values arrive in USD; until the FX rate is known
// they stay in USD (never show a wrong number). decimals < 0: 2 below 100, else 0.
static Fiat shown_fiat() { return (s_cfg.currency != USD && s_st.fx_ok) ? (Fiat)s_cfg.currency : USD; }
static void money(double usd, int decimals, char *b, size_t n, bool with_prefix = true) {
    Fiat f = shown_fiat();
    double v = f == USD ? usd : usd * s_st.fx;
    if (decimals < 0) decimals = fabs(v) < 100 ? 2 : 0;
    if (fabs(v) >= 100000) decimals = 0;  // cents are noise at this size (ARS/COP) and cost width
    fmt_money(v, decimals, with_prefix ? fiat_prefix(f) : "", b, n);
}

void ui_set_ranges(uint8_t dash, uint8_t detail, void (*on_change)(uint8_t dash, uint8_t detail)) {
    if (dash < RANGE_COUNT) s_dash_range = (ChartRange)dash;
    if (detail < RANGE_COUNT) s_det_range = (ChartRange)detail;
    s_range_cb = on_change;
}

void ui_set_font_size(uint8_t level) {
    // +4 and up overlaps the fixed-position asset tiles, so "large" stops at +2.
    static const int DELTA[] = {-2, 0, 2};
    s_font_delta = DELTA[level < 3 ? level : 1];
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *txt = "") {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, txt);
    return l;
}

static lv_obj_t *box(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    // Not clickable: a tap on plain layout lands on the page and turns it (see on_page_tap).
    lv_obj_clear_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    return o;
}

static lv_obj_t *flex(lv_obj_t *parent, lv_flex_flow_t flow, lv_coord_t gap) {
    lv_obj_t *o = box(parent);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_style_pad_gap(o, gap, 0);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    return o;
}

static lv_obj_t *icon(lv_obj_t *parent, Asset a, lv_coord_t size, const lv_font_t *font, lv_obj_t **lbl_out = nullptr) {
    lv_obj_t *c = box(parent);
    lv_obj_set_size(c, size, size);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(ASSET_COL[a]), 0);
    lv_obj_t *l = label(c, font, 0x000000, ASSET_GLYPH[a]);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    return c;
}

static lv_obj_t *pill(lv_obj_t *parent, lv_obj_t **lbl, const lv_font_t *font) {
    lv_obj_t *p = box(parent);
    lv_obj_set_size(p, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(p, 999, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_20, 0);
    lv_obj_set_style_pad_hor(p, 10, 0);
    lv_obj_set_style_pad_ver(p, 4, 0);
    *lbl = label(p, font, C_TX2, "--");
    return p;
}

static void set_pill(lv_obj_t *p, lv_obj_t *lbl, double pct, bool valid) {
    char b[24], t[32];
    if (!valid) {
        lv_label_set_text(lbl, "--");
        lv_obj_set_style_bg_color(p, lv_color_hex(C_CARD2), 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(C_TX2), 0);
        return;
    }
    fmt_pct(pct, b, sizeof b);
    snprintf(t, sizeof t, "%s %s", pct >= 0 ? LV_SYMBOL_UP : LV_SYMBOL_DOWN, b);
    lv_label_set_text(lbl, t);
    uint32_t c = pct >= 0 ? C_UP : C_DN;
    lv_obj_set_style_bg_color(p, lv_color_hex(c), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(c), 0);
}

static void set_chg_label(lv_obj_t *l, double pct, bool valid) {
    char b[24];
    if (!valid) { lv_label_set_text(l, "--"); lv_obj_set_style_text_color(l, lv_color_hex(C_DIM), 0); return; }
    fmt_pct(pct, b, sizeof b);
    lv_label_set_text(l, b);
    lv_obj_set_style_text_color(l, lv_color_hex(pct >= 0 ? C_UP : C_DN), 0);
}

static void style_segmented(lv_obj_t *bm, const lv_font_t *font) {
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bm, 0, 0);
    lv_obj_set_style_pad_all(bm, 0, 0);
    lv_obj_set_style_pad_gap(bm, 4, 0);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(bm, 0, LV_PART_ITEMS);
    lv_obj_set_style_border_width(bm, 0, LV_PART_ITEMS);
    lv_obj_set_style_radius(bm, 8, LV_PART_ITEMS);
    lv_obj_set_style_text_font(bm, font, LV_PART_ITEMS);
    lv_obj_set_style_text_color(bm, lv_color_hex(C_DIM), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(bm, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(bm, lv_color_hex(C_CARD2), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(bm, lv_color_hex(C_TX), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(bm, lv_color_hex(C_LINE), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(bm, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_btnmatrix_set_btn_ctrl_all(bm, LV_BTNMATRIX_CTRL_CHECKABLE);
    lv_btnmatrix_set_one_checked(bm, true);
}

// Faded area under the chart line (adapted from LVGL's lv_example_chart_2).
static void chart_area_cb(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target(e);
    lv_obj_draw_part_dsc_t *dsc = lv_event_get_draw_part_dsc(e);
    if (dsc->part != LV_PART_ITEMS || !dsc->p1 || !dsc->p2) return;
    lv_draw_mask_line_param_t line_mask;
    lv_draw_mask_line_points_init(&line_mask, dsc->p1->x, dsc->p1->y, dsc->p2->x, dsc->p2->y,
                                  LV_DRAW_MASK_LINE_SIDE_BOTTOM);
    int16_t line_id = lv_draw_mask_add(&line_mask, NULL);
    lv_coord_t h = lv_obj_get_height(obj);
    lv_draw_mask_fade_param_t fade;
    lv_draw_mask_fade_init(&fade, &obj->coords, LV_OPA_COVER, obj->coords.y1 + h / 8, LV_OPA_TRANSP, obj->coords.y2);
    int16_t fade_id = lv_draw_mask_add(&fade, NULL);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_opa = LV_OPA_40;
    r.bg_color = dsc->line_dsc->color;
    lv_area_t a;
    a.x1 = dsc->p1->x;
    a.x2 = dsc->p2->x - 1;
    a.y1 = LV_MIN(dsc->p1->y, dsc->p2->y);
    a.y2 = obj->coords.y2;
    lv_draw_rect(dsc->draw_ctx, &r, &a);
    lv_draw_mask_free_param(&line_mask);
    lv_draw_mask_free_param(&fade);
    lv_draw_mask_remove_id(line_id);
    lv_draw_mask_remove_id(fade_id);
}

// Y-axis price references: one label per inner grid line (25/50/75 % of the height),
// right-aligned just above the line. Edge lines stay unlabeled (the max/min labels sit there).
#define CHART_DIV_LINES 5
#define CHART_YREF (CHART_DIV_LINES - 2)
struct ChartAxis { lv_obj_t *y[CHART_YREF]; };
static ChartAxis s_axis[2];
static int s_axis_used = 0;

static lv_obj_t *make_chart(lv_obj_t *parent, lv_chart_series_t **ser, lv_obj_t **max_lbl, lv_obj_t **min_lbl) {
    lv_obj_t *c = lv_chart_create(parent);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_radius(c, 0, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_set_style_pad_top(c, 18, 0);
    lv_obj_set_style_pad_bottom(c, 16, 0);
    lv_obj_set_style_line_color(c, lv_color_hex(0x161d28), 0);
    lv_obj_set_style_line_dash_width(c, 3, 0);
    lv_obj_set_style_line_dash_gap(c, 5, 0);
    lv_chart_set_div_line_count(c, CHART_DIV_LINES, 0);
    lv_chart_set_type(c, LV_CHART_TYPE_LINE);
    lv_chart_set_range(c, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    lv_obj_set_style_size(c, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(c, 3, LV_PART_ITEMS);
    lv_obj_clear_flag(c, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
    *ser = lv_chart_add_series(c, lv_color_hex(C_UP), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_add_event_cb(c, chart_area_cb, LV_EVENT_DRAW_PART_BEGIN, NULL);
    *max_lbl = label(c, FS(12), C_TX2);
    *min_lbl = label(c, FS(12), C_TX2);
    lv_obj_add_flag(*max_lbl, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(*min_lbl, LV_OBJ_FLAG_IGNORE_LAYOUT);
    ChartAxis *ax = &s_axis[s_axis_used++ % 2];
    for (int i = 0; i < CHART_YREF; ++i) {
        ax->y[i] = label(c, FS(12), C_DIM);
        lv_obj_add_flag(ax->y[i], LV_OBJ_FLAG_IGNORE_LAYOUT);
        // Dark backing so the plotted line passing behind doesn't strike the text through.
        lv_obj_set_style_bg_color(ax->y[i], lv_color_hex(C_BG), 0);
        lv_obj_set_style_bg_opa(ax->y[i], LV_OPA_70, 0);
        lv_obj_set_style_pad_hor(ax->y[i], 3, 0);
        lv_obj_set_style_radius(ax->y[i], 4, 0);
    }
    lv_obj_set_user_data(c, ax);
    return c;
}

// Plot `n` values; labels the max/min at their x position.
static void fill_chart(lv_obj_t *c, lv_chart_series_t *ser, lv_obj_t *mx_l, lv_obj_t *mn_l, const float *v, int n,
                       uint32_t color) {
    if (n < 2) {
        lv_chart_set_point_count(c, 2);
        lv_chart_set_all_value(c, ser, LV_CHART_POINT_NONE);
        lv_label_set_text(mx_l, "Cargando grafico...");
        lv_obj_align(mx_l, LV_ALIGN_CENTER, 0, 0);
        lv_label_set_text(mn_l, "");
        if (ChartAxis *ax = (ChartAxis *)lv_obj_get_user_data(c))
            for (int i = 0; i < CHART_YREF; ++i) lv_label_set_text(ax->y[i], "");
        return;
    }
    float mn = v[0], mx = v[0];
    int imn = 0, imx = 0;
    for (int i = 1; i < n; ++i) {
        if (v[i] < mn) { mn = v[i]; imn = i; }
        if (v[i] > mx) { mx = v[i]; imx = i; }
    }
    float span = mx - mn;
    if (span <= 0) span = 1;
    lv_chart_set_point_count(c, n);
    for (int i = 0; i < n; ++i) ser->y_points[i] = (lv_coord_t)(40 + (v[i] - mn) / span * 920);
    lv_chart_set_series_color(c, ser, lv_color_hex(color));
    lv_chart_refresh(c);

    char b[24];
    lv_obj_update_layout(c);
    lv_coord_t cw = lv_obj_get_content_width(c);
    auto xpos = [&](int i) { return (lv_coord_t)(i * (cw - 1) / (n - 1)); };
    money(mx, -1, b, sizeof b);
    lv_label_set_text(mx_l, b);
    lv_obj_update_layout(mx_l);
    lv_coord_t lw = lv_obj_get_width(mx_l);
    lv_coord_t x = LV_CLAMP(0, xpos(imx) - lw / 2, cw - lw);
    lv_obj_set_align(mx_l, LV_ALIGN_TOP_LEFT);  // the "Cargando grafico..." state centered it
    lv_obj_set_pos(mx_l, x, -16);
    money(mn, -1, b, sizeof b);
    lv_label_set_text(mn_l, b);
    lv_obj_update_layout(mn_l);
    lw = lv_obj_get_width(mn_l);
    x = LV_CLAMP(0, xpos(imn) - lw / 2, cw - lw);
    lv_obj_set_pos(mn_l, x, lv_obj_get_content_height(c) + 1);

    // Grid line k (0 = top) is drawn at k*h/(DIV-1); the plot maps mn..mx onto 40..960 of 0..1000.
    if (ChartAxis *ax = (ChartAxis *)lv_obj_get_user_data(c)) {
        lv_coord_t h = lv_obj_get_content_height(c);
        for (int i = 0; i < CHART_YREF; ++i) {
            int k = i + 1;
            float y = 1000.0f * (1.0f - (float)k / (CHART_DIV_LINES - 1));
            money(mn + (y - 40.0f) / 920.0f * span, -1, b, sizeof b);
            lv_label_set_text(ax->y[i], b);
            lv_obj_update_layout(ax->y[i]);
            lv_obj_set_pos(ax->y[i], cw - lv_obj_get_width(ax->y[i]),
                           (lv_coord_t)(h * k / (CHART_DIV_LINES - 1)) - lv_obj_get_height(ax->y[i]) - 1);
        }
    }
}

static Header make_header(lv_obj_t *tile, const char *title) {
    Header h;
    lv_obj_t *row = box(tile);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 22);
    h.title = label(row, FS(14), C_TX2, title);
    lv_obj_set_style_text_letter_space(h.title, 1, 0);
    lv_obj_align(h.title, LV_ALIGN_LEFT_MID, 0, 0);
    h.batt = label(row, FS(14), C_TX2, "");
    lv_obj_align(h.batt, LV_ALIGN_RIGHT_MID, 0, 0);
    h.status = label(row, FS(14), C_DIM, "");
    lv_obj_align_to(h.status, h.batt, LV_ALIGN_OUT_LEFT_MID, -10, 0);
    return h;
}

static lv_obj_t *make_footer(lv_obj_t *tile, int page) {
    lv_obj_t *row = box(tile);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 18);
    lv_obj_t *l = label(row, FS(12), C_DIM, "");
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *dots = flex(row, LV_FLEX_FLOW_ROW, 5);
    lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(dots, LV_ALIGN_RIGHT_MID, 0, 0);
    for (int i = 0; i < PAGE_COUNT; ++i) {
        lv_obj_t *d = box(dots);
        lv_obj_set_size(d, i == page ? 16 : 6, 6);
        lv_obj_set_style_radius(d, 3, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(i == page ? C_TX2 : 0x2a3240), 0);
    }
    return l;
}

static int s_page = 0;

// Pages turn by tapping: left half = previous, right half = next (wrapping). No swiping.
static void on_page_tap(lv_event_t *) {
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    ui_goto_page((s_page + (p.x < W / 2 ? PAGE_COUNT - 1 : 1)) % PAGE_COUNT);
}

static lv_obj_t *make_tile(int col) {
    lv_obj_t *t = lv_tileview_add_tile(s_tv, col, 0, LV_DIR_NONE);
    lv_obj_add_event_cb(t, on_page_tap, LV_EVENT_SHORT_CLICKED, NULL);
    for (int side = 0; side < 2; ++side) {  // faint arrows at the edges: tap here to turn
        lv_obj_t *ar = label(t, FS(14), C_DIM, side ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT);
        lv_obj_add_flag(ar, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(ar, side ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, side ? 16 : -16, 0);
    }
    lv_obj_set_style_pad_hor(t, 20, 0);
    lv_obj_set_style_pad_top(t, 12, 0);
    lv_obj_set_style_pad_bottom(t, 8, 0);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(t, 0, 0);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
    return t;
}

static void spacer(lv_obj_t *parent, lv_coord_t h) {
    lv_obj_t *s = box(parent);
    lv_obj_set_size(s, 1, h);
}

// ── events ──────────────────────────────────────────────────────────────────
static void render_dashboard();
static void render_detail();

static void on_dash_range(lv_event_t *e) {
    uint16_t id = lv_btnmatrix_get_selected_btn(lv_event_get_target(e));
    if (id < RANGE_COUNT) { s_dash_range = (ChartRange)id; render_dashboard(); if (s_range_cb) s_range_cb(s_dash_range, s_det_range); }
}
static void on_det_range(lv_event_t *e) {
    uint16_t id = lv_btnmatrix_get_selected_btn(lv_event_get_target(e));
    if (id < RANGE_COUNT) { s_det_range = (ChartRange)id; render_detail(); if (s_range_cb) s_range_cb(s_dash_range, s_det_range); }
}
static void on_det_asset(lv_event_t *e) {
    uint16_t id = lv_btnmatrix_get_selected_btn(lv_event_get_target(e));
    if (id < ASSET_COUNT) { s_det_asset = (Asset)id; render_detail(); }
}
static void on_tile_click(lv_event_t *e) {
    Asset a = (Asset)(intptr_t)lv_event_get_user_data(e);
    ui_select_asset(a);
    ui_goto_page(1);
}
static void on_refresh(lv_event_t *) {
    if (s_refresh_cb) s_refresh_cb();
    ui_toast("Actualizando saldos...");
}

// ── build ───────────────────────────────────────────────────────────────────
static const char *RANGE_MAP[] = {"1H", "12H", "24H", "7D", "30D", ""};
static const char *ASSET_MAP[] = {"BTC", "ETH", "SOL", ""};

static void build_dashboard(lv_obj_t *t) {
    s_hdr[0] = make_header(t, "CRYPTO WALLET");
    spacer(t, 8);
    // Title row: "Valor total (USD)" on the left, next-refresh countdowns on the right.
    lv_obj_t *hr = box(t);
    lv_obj_set_size(hr, lv_pct(100), lv_font_get_line_height(FS(14)));
    d_total_title = label(hr, FS(14), C_TX2, "Valor total (USD)");
    lv_obj_align(d_total_title, LV_ALIGN_LEFT_MID, 0, 0);
    d_next = label(hr, FS(14), C_TX2, "");
    lv_label_set_recolor(d_next, true);
    lv_obj_align(d_next, LV_ALIGN_RIGHT_MID, 0, 0);
    // Total in the display currency, and the same total small in the second currency.
    lv_obj_t *tr = flex(t, LV_FLEX_FLOW_ROW, 14);
    lv_obj_set_flex_align(tr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    d_total = label(tr, s_landscape ? FS(48) : FS(46), C_TX, "--");
    d_total2 = label(tr, FS(20), C_TX2, "");
    lv_obj_set_style_pad_bottom(d_total2, 8, 0);  // roughly on the big number's baseline
    lv_obj_add_flag(d_total2, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(d_total, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(d_total, on_page_tap, LV_EVENT_SHORT_CLICKED, NULL);  // a short tap turns the page
    lv_obj_add_event_cb(d_total, on_refresh, LV_EVENT_LONG_PRESSED, NULL);

    lv_obj_t *row = box(t);
    lv_obj_set_size(row, lv_pct(100), 32);
    lv_obj_t *pr = flex(row, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_flex_align(pr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(pr, LV_ALIGN_LEFT_MID, 0, 0);
    d_pill = pill(pr, &d_pill_lbl, FS(16));
    label(pr, FS(14), C_DIM, "24 h");
    d_range = lv_btnmatrix_create(row);
    lv_btnmatrix_set_map(d_range, RANGE_MAP);
    style_segmented(d_range, FS(14));
    lv_obj_set_size(d_range, 220 + 5 * s_font_delta, 30);
    lv_obj_align(d_range, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_btnmatrix_set_btn_ctrl(d_range, s_dash_range, LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(d_range, on_dash_range, LV_EVENT_VALUE_CHANGED, NULL);

    d_chart = make_chart(t, &d_ser, &d_max, &d_min);
    lv_obj_set_width(d_chart, lv_pct(100));
    lv_obj_set_flex_grow(d_chart, 1);

    lv_obj_t *bar = flex(t, LV_FLEX_FLOW_ROW, 3);
    lv_obj_set_size(bar, lv_pct(100), 6);
    lv_obj_set_style_radius(bar, 3, 0);
    lv_obj_set_style_clip_corner(bar, true, 0);
    for (int a = 0; a < ASSET_COUNT; ++a) {
        d_alloc[a] = box(bar);
        lv_obj_set_height(d_alloc[a], lv_pct(100));
        lv_obj_set_style_bg_opa(d_alloc[a], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d_alloc[a], lv_color_hex(ASSET_COL[a]), 0);
        lv_obj_set_flex_grow(d_alloc[a], 1);
    }
    spacer(t, 10);

    lv_obj_t *tiles = flex(t, s_landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN, s_landscape ? 10 : 8);
    lv_obj_set_width(tiles, lv_pct(100));
    for (int a = 0; a < ASSET_COUNT; ++a) {
        Tile &tl = d_tiles[a];
        tl.card = box(tiles);
        lv_obj_set_style_bg_opa(tl.card, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(tl.card, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_border_color(tl.card, lv_color_hex(C_LINE), 0);
        lv_obj_set_style_border_width(tl.card, 1, 0);
        lv_obj_set_style_radius(tl.card, 14, 0);
        lv_obj_set_style_pad_all(tl.card, 10, 0);
        lv_obj_add_flag(tl.card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(tl.card, lv_color_hex(C_CARD2), LV_STATE_PRESSED);
        lv_obj_add_event_cb(tl.card, on_tile_click, LV_EVENT_CLICKED, (void *)(intptr_t)a);
        if (s_landscape) {
            lv_obj_set_flex_grow(tl.card, 1);
            lv_obj_set_height(tl.card, 92);
            lv_obj_t *ic = icon(tl.card, (Asset)a, 22, FS(12));
            lv_obj_align(ic, LV_ALIGN_TOP_LEFT, 0, 0);
            lv_obj_t *sym = label(tl.card, FS(16), C_TX, asset_symbol((Asset)a));
            lv_obj_align(sym, LV_ALIGN_TOP_LEFT, 30, 2);
            tl.pct = label(tl.card, FS(12), C_DIM, "");
            lv_obj_align(tl.pct, LV_ALIGN_TOP_RIGHT, 0, 4);
            tl.value = label(tl.card, FS(22), C_TX, "--");
            lv_obj_align(tl.value, LV_ALIGN_LEFT_MID, 0, 6);
            tl.amount = label(tl.card, FS(12), C_TX2, "");
            lv_obj_align(tl.amount, LV_ALIGN_BOTTOM_LEFT, 0, 0);
            tl.chg = label(tl.card, FS(12), C_DIM, "");
            lv_obj_align(tl.chg, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
        } else {
            lv_obj_set_size(tl.card, lv_pct(100), 62);
            lv_obj_t *ic = icon(tl.card, (Asset)a, 38, FS(18));
            lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_t *nm = label(tl.card, FS(18), C_TX, asset_name((Asset)a));
            lv_obj_align(nm, LV_ALIGN_TOP_LEFT, 50, 0);
            tl.amount = label(tl.card, FS(14), C_TX2, "");
            lv_obj_align(tl.amount, LV_ALIGN_BOTTOM_LEFT, 50, 0);
            tl.value = label(tl.card, FS(20), C_TX, "--");
            lv_obj_align(tl.value, LV_ALIGN_TOP_RIGHT, 0, 0);
            tl.chg = label(tl.card, FS(14), C_DIM, "");
            lv_obj_align(tl.chg, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
            tl.pct = label(tl.card, FS(14), C_DIM, "");
            lv_obj_align(tl.pct, LV_ALIGN_BOTTOM_RIGHT, -70, 0);
        }
    }
    spacer(t, 6);
    s_footer[0] = make_footer(t, 0);
}

static void build_detail(lv_obj_t *t) {
    s_hdr[1] = make_header(t, "BITCOIN");
    t_sel = lv_btnmatrix_create(lv_obj_get_parent(s_hdr[1].title));
    lv_btnmatrix_set_map(t_sel, ASSET_MAP);
    style_segmented(t_sel, FS(12));
    lv_obj_set_size(t_sel, 150, 22);
    lv_obj_align(t_sel, LV_ALIGN_CENTER, s_landscape ? 0 : 10, 0);
    lv_btnmatrix_set_btn_ctrl(t_sel, s_det_asset, LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(t_sel, on_det_asset, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(s_hdr[1].status, LV_OBJ_FLAG_HIDDEN);
    spacer(t, 12);

    // The coin's price is the big number; the position (value, amount, share) sits beside it, smaller.
    lv_obj_t *row = box(t);
    lv_obj_set_size(row, lv_pct(100), s_landscape ? 84 : 142);
    t_icon = icon(row, BTC, 56, FS(28), &t_icon_lbl);
    lv_obj_align(t_icon, LV_ALIGN_TOP_LEFT, 0, 12);
    lv_obj_t *col = flex(row, LV_FLEX_FLOW_COLUMN, 0);
    lv_obj_align(col, LV_ALIGN_TOP_LEFT, 72, 0);
    lv_obj_t *ph = flex(col, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_flex_align(ph, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    label(ph, FS(14), C_TX2, "Precio");
    t_pill = pill(ph, &t_pill_lbl, FS(14));
    t_price = label(col, FS(38), C_TX, "--");
    lv_obj_t *pc = flex(row, LV_FLEX_FLOW_COLUMN, s_landscape ? 2 : 0);
    if (s_landscape) {
        lv_obj_set_flex_align(pc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_align(pc, LV_ALIGN_TOP_RIGHT, 0, 0);
    } else {
        lv_obj_align(pc, LV_ALIGN_TOP_LEFT, 72, 80);
    }
    label(pc, FS(14), C_TX2, "Tu posicion");
    t_value = label(pc, FS(24), C_TX, "--");
    t_amount = label(pc, FS(14), C_TX2, "");

    t_chart = make_chart(t, &t_ser, &t_max, &t_min);
    lv_obj_set_width(t_chart, lv_pct(100));
    lv_obj_set_flex_grow(t_chart, 1);

    lv_obj_t *bot = box(t);
    lv_obj_set_size(bot, lv_pct(100), s_landscape ? 34 : 64);
    t_range = lv_btnmatrix_create(bot);
    lv_btnmatrix_set_map(t_range, RANGE_MAP);
    style_segmented(t_range, FS(14));
    lv_obj_set_size(t_range, 210 + 5 * s_font_delta, 30);
    lv_obj_align(t_range, s_landscape ? LV_ALIGN_LEFT_MID : LV_ALIGN_TOP_LEFT, 0, 0);
    lv_btnmatrix_set_btn_ctrl(t_range, s_det_range, LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(t_range, on_det_range, LV_EVENT_VALUE_CHANGED, NULL);
    t_hilo = label(bot, FS(14), C_TX2, "");
    lv_obj_set_style_text_align(t_hilo, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_recolor(t_hilo, true);
    lv_obj_align(t_hilo, s_landscape ? LV_ALIGN_RIGHT_MID : LV_ALIGN_BOTTOM_LEFT, 0, 0);
    spacer(t, 4);
    s_footer[1] = make_footer(t, 1);
}

static void build_distribution(lv_obj_t *t) {
    s_hdr[2] = make_header(t, "DISTRIBUCION");
    spacer(t, s_landscape ? 14 : 18);
    lv_obj_t *row = flex(t, s_landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN, s_landscape ? 26 : 18);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_coord_t d = s_landscape ? 220 : 210;
    lv_obj_t *donut = box(row);
    lv_obj_set_size(donut, d, d);
    for (int a = 0; a < ASSET_COUNT; ++a) {
        lv_obj_t *arc = lv_arc_create(donut);
        lv_obj_set_size(arc, d, d);
        lv_obj_center(arc);
        lv_arc_set_rotation(arc, 270);
        lv_arc_set_bg_angles(arc, 0, 0);
        lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 22, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc, lv_color_hex(ASSET_COL[a]), LV_PART_INDICATOR);
        lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
        lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
        lv_arc_set_angles(arc, 0, 0);
        p_arc[a] = arc;
    }
    lv_obj_t *center = flex(donut, LV_FLEX_FLOW_COLUMN, 2);
    lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_center(center);
    label(center, FS(14), C_TX2, "Total");
    p_total = label(center, FS(26), C_TX, "--");
    p_total_chg = label(center, FS(14), C_DIM, "");

    lv_obj_t *leg = flex(row, LV_FLEX_FLOW_COLUMN, 16);
    lv_obj_set_flex_grow(leg, s_landscape ? 1 : 0);
    if (!s_landscape) lv_obj_set_width(leg, lv_pct(100));
    for (int a = 0; a < ASSET_COUNT; ++a) {
        lv_obj_t *it = box(leg);
        lv_obj_set_size(it, lv_pct(100), 40);
        lv_obj_t *ic = icon(it, (Asset)a, 32, FS(16));
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
        p_leg_name[a] = label(it, FS(16), C_TX, asset_name((Asset)a));
        lv_obj_align(p_leg_name[a], LV_ALIGN_TOP_LEFT, 44, 0);
        p_leg_val[a] = label(it, FS(14), C_TX2, "");
        lv_obj_align(p_leg_val[a], LV_ALIGN_BOTTOM_LEFT, 44, 0);
        p_leg_pct[a] = label(it, FS(16), C_TX, "");
        lv_obj_align(p_leg_pct[a], LV_ALIGN_TOP_RIGHT, 0, 0);
    }

    lv_obj_t *grow = box(t);
    lv_obj_set_flex_grow(grow, 1);
    lv_obj_t *wl = flex(t, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_width(wl, lv_pct(100));
    for (int a = 0; a < ASSET_COUNT; ++a) {
        lv_obj_t *c = box(wl);
        lv_obj_set_flex_grow(c, 1);
        lv_obj_set_height(c, 74);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_border_color(c, lv_color_hex(C_LINE), 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_radius(c, 12, 0);
        lv_obj_set_style_pad_all(c, 9, 0);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
        char b[24];
        snprintf(b, sizeof b, "WALLETS %s", asset_symbol((Asset)a));
        lv_obj_t *h = label(c, FS(12), C_DIM, b);
        lv_obj_set_style_text_letter_space(h, 1, 0);
        p_wallet_lbl[a] = label(c, FS(12), C_TX, "");
        lv_label_set_recolor(p_wallet_lbl[a], true);
        lv_obj_set_style_text_line_space(p_wallet_lbl[a], 3, 0);
    }
    spacer(t, 6);
    s_footer[2] = make_footer(t, 2);
}

// Market: every coin's price, 24h change and a 24h sparkline, at a glance.
struct MarketRow { lv_obj_t *price, *chg, *hilo, *spark; lv_chart_series_t *ser; };
static MarketRow m_rows[ASSET_COUNT];

static void build_market(lv_obj_t *t) {
    s_hdr[3] = make_header(t, "MERCADO");
    spacer(t, 8);
    lv_obj_t *list = flex(t, LV_FLEX_FLOW_COLUMN, 8);
    lv_obj_set_width(list, lv_pct(100));
    lv_obj_set_flex_grow(list, 1);
    for (int a = 0; a < ASSET_COUNT; ++a) {
        MarketRow &m = m_rows[a];
        lv_obj_t *c = box(list);
        lv_obj_set_width(c, lv_pct(100));
        lv_obj_set_flex_grow(c, 1);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_border_color(c, lv_color_hex(C_LINE), 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_radius(c, 14, 0);
        lv_obj_set_style_pad_hor(c, 12, 0);
        lv_obj_set_style_pad_ver(c, 8, 0);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(c, 12, 0);
        icon(c, (Asset)a, 38, FS(18));
        lv_obj_t *nm = flex(c, LV_FLEX_FLOW_COLUMN, 2);
        lv_obj_set_width(nm, s_landscape ? 110 : 84);
        label(nm, FS(18), C_TX, asset_symbol((Asset)a));
        lv_obj_t *full = label(nm, FS(12), C_TX2, asset_name((Asset)a));
        lv_label_set_long_mode(full, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(full, lv_pct(100));
        m.spark = lv_chart_create(c);
        lv_obj_remove_style_all(m.spark);  // first: it also drops the size and grow set below
        lv_obj_set_flex_grow(m.spark, 1);
        lv_obj_set_height(m.spark, lv_pct(85));
        lv_chart_set_type(m.spark, LV_CHART_TYPE_LINE);
        lv_chart_set_div_line_count(m.spark, 0, 0);
        lv_chart_set_range(m.spark, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
        lv_obj_set_style_line_width(m.spark, 2, LV_PART_ITEMS);
        lv_obj_set_style_size(m.spark, 0, LV_PART_INDICATOR);
        lv_obj_clear_flag(m.spark, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
        m.ser = lv_chart_add_series(m.spark, lv_color_hex(C_UP), LV_CHART_AXIS_PRIMARY_Y);
        lv_obj_t *pr = flex(c, LV_FLEX_FLOW_COLUMN, 2);
        lv_obj_set_flex_align(pr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_set_width(pr, s_landscape ? 170 : 130);
        m.price = label(pr, FS(s_landscape ? 22 : 20), C_TX, "--");
        m.chg = label(pr, FS(14), C_DIM, "");
        m.hilo = label(pr, FS(12), C_DIM, "");
    }
    spacer(t, 6);
    s_footer[3] = make_footer(t, 3);
}

static void build_setup() {
    s_setup = box(lv_scr_act());
    lv_obj_add_flag(s_setup, LV_OBJ_FLAG_CLICKABLE);  // swallow taps: nothing behind turns
    lv_obj_set_size(s_setup, W, H);
    lv_obj_set_style_bg_opa(s_setup, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_setup, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_all(s_setup, 28, 0);
    lv_obj_set_flex_flow(s_setup, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_setup, 10, 0);
    lv_obj_t *icons = flex(s_setup, LV_FLEX_FLOW_ROW, 8);
    for (int a = 0; a < ASSET_COUNT; ++a) icon(icons, (Asset)a, 34, FS(18));
    spacer(s_setup, 4);
    label(s_setup, FS(32), C_TX, "Crypto Wallet");
    lv_obj_t *sub = label(s_setup, FS(16), C_TX2, "Configura el dispositivo desde tu computadora:");
    lv_label_set_long_mode(sub, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(sub, lv_pct(100));
    spacer(s_setup, 4);
    const char *steps[] = {"Conecta el dispositivo por USB-C",
                           "Abre la app Configurador (Chrome o Edge)",
                           "Elige tu WiFi y pega tus direcciones BTC, ETH y SOL"};
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *r = box(s_setup);
        lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_t *n = box(r);
        lv_obj_set_size(n, 28, 28);
        lv_obj_set_style_radius(n, 14, 0);
        lv_obj_set_style_bg_opa(n, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(n, lv_color_hex(C_CARD2), 0);
        char b[4];
        snprintf(b, sizeof b, "%d", i + 1);
        lv_obj_center(label(n, FS(14), C_TX, b));
        lv_obj_t *l = label(r, FS(18), C_TX, steps[i]);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, W - 56 - 42);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 42, 0);
    }
    lv_obj_t *g = box(s_setup);
    lv_obj_set_flex_grow(g, 1);
    s_setup_id = label(s_setup, FS(14), C_DIM, "");
    lv_obj_add_flag(s_setup, LV_OBJ_FLAG_HIDDEN);
}

// Boot splash: a Bitcoin mark (orange disc, "B" with the two strokes of the currency
// sign), the product name, the three assets and a spinner. Drawn with LVGL primitives.
static void build_splash() {
    s_splash = box(lv_scr_act());
    lv_obj_add_flag(s_splash, LV_OBJ_FLAG_CLICKABLE);  // swallow taps: nothing behind turns
    lv_obj_set_size(s_splash, W, H);
    lv_obj_set_style_bg_opa(s_splash, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_splash, lv_color_hex(C_BG), 0);

    const lv_coord_t D = s_landscape ? 132 : 150;
    lv_obj_t *coin = box(s_splash);
    lv_obj_set_size(coin, D, D);
    lv_obj_set_style_radius(coin, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(coin, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(coin, lv_color_hex(ASSET_COL[BTC]), 0);
    lv_obj_set_style_shadow_width(coin, 60, 0);
    lv_obj_set_style_shadow_color(coin, lv_color_hex(ASSET_COL[BTC]), 0);
    lv_obj_set_style_shadow_opa(coin, LV_OPA_40, 0);
    lv_obj_align(coin, LV_ALIGN_CENTER, 0, s_landscape ? -58 : -80);
    lv_obj_t *b = label(coin, &lv_font_montserrat_48, 0xffffff, "B");
    lv_obj_center(b);
    lv_obj_update_layout(coin);
    // The two vertical strokes of the bitcoin sign, above and below the B's stem.
    lv_coord_t bw = lv_obj_get_width(b), bh = lv_obj_get_height(b);
    for (int i = 0; i < 2; ++i)
        for (int k = 0; k < 2; ++k) {
            lv_obj_t *s = box(coin);
            lv_obj_set_size(s, 5, 12);
            lv_obj_set_style_radius(s, 2, 0);
            lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(s, lv_color_hex(0xffffff), 0);
            lv_obj_align(s, LV_ALIGN_CENTER, -bw / 2 + 9 + i * 12, (k ? 1 : -1) * (bh / 2 - 2));
        }
    lv_obj_t *t = label(s_splash, FS(32), C_TX, "Crypto Wallet");
    lv_obj_align_to(t, coin, LV_ALIGN_OUT_BOTTOM_MID, 0, 26);
    lv_obj_t *sub = label(s_splash, FS(14), C_TX2, "BTC  -  ETH  -  SOL");
    lv_obj_set_style_text_letter_space(sub, 2, 0);
    lv_obj_align_to(sub, t, LV_ALIGN_OUT_BOTTOM_MID, 0, 6);
    lv_obj_t *sp = lv_spinner_create(s_splash, 1100, 70);
    lv_obj_set_size(sp, 34, 34);
    lv_obj_set_style_arc_width(sp, 4, 0);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_CARD2), 0);
    lv_obj_set_style_arc_color(sp, lv_color_hex(ASSET_COL[BTC]), LV_PART_INDICATOR);
    lv_obj_align(sp, LV_ALIGN_BOTTOM_MID, 0, s_landscape ? -30 : -48);
}

// Proximity lock: covers everything (and swallows touches) while the owner's iPhone is away.
// Optionally lists the market prices, which say nothing about the holdings.
static void build_lock() {
    s_lock = box(lv_scr_act());
    lv_obj_set_size(s_lock, W, H);
    lv_obj_set_style_bg_opa(s_lock, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_lock, lv_color_hex(C_BG), 0);
    lv_obj_add_flag(s_lock, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(s_lock, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_lock, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_lock, 8, 0);

    // Padlock: a ring for the shackle, half hidden behind the body.
    lv_obj_t *pad = box(s_lock);
    lv_obj_set_size(pad, 76, 88);
    lv_obj_t *shackle = box(pad);
    lv_obj_set_size(shackle, 50, 64);
    lv_obj_set_style_radius(shackle, 25, 0);
    lv_obj_set_style_border_width(shackle, 8, 0);
    lv_obj_set_style_border_color(shackle, lv_color_hex(C_TX2), 0);
    lv_obj_align(shackle, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_t *body = box(pad);
    lv_obj_set_size(body, 76, 54);
    lv_obj_set_style_radius(body, 10, 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(body, lv_color_hex(C_TX2), 0);
    lv_obj_align(body, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_t *hole = box(body);
    lv_obj_set_size(hole, 12, 20);
    lv_obj_set_style_radius(hole, 6, 0);
    lv_obj_set_style_bg_opa(hole, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(hole, lv_color_hex(C_BG), 0);
    lv_obj_center(hole);

    lv_obj_t *t = label(s_lock, FS(32), C_TX, "Bloqueado");
    lv_obj_set_style_pad_top(t, 8, 0);
    label(s_lock, FS(16), C_TX2, "Acerca tu iPhone para ver el portafolio");

    s_lock_prices = flex(s_lock, LV_FLEX_FLOW_COLUMN, 6);
    lv_obj_set_style_pad_top(s_lock_prices, 18, 0);
    lv_obj_set_flex_align(s_lock_prices, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int a = 0; a < ASSET_COUNT; ++a) {
        s_lock_row[a] = label(s_lock_prices, FS(20), C_TX, "");
        lv_label_set_recolor(s_lock_row[a], true);
    }
    lv_obj_add_flag(s_lock, LV_OBJ_FLAG_HIDDEN);
}

static void render_lock() {
    for (int a = 0; a < ASSET_COUNT; ++a) {
        const AssetState &as = s_st.assets[a];
        char p[32] = "--", c[24] = "";
        if (as.price_ok) { money(as.price, 2, p, sizeof p); fmt_pct(as.change_pct, c, sizeof c); }
        lv_label_set_text_fmt(s_lock_row[a], "#%06lx %s#   %s   #%06lx %s#", (unsigned long)ASSET_COL[a],
                              asset_symbol((Asset)a), p, (unsigned long)(as.change_pct >= 0 ? C_UP : C_DN), c);
    }
}

// Price-update flash: one low-intensity fade, no repeat.
#define C_FLASH_DN 0xfb923c
static const int32_t FLASH_PEAK_OPA = 56;   // ~22 % of the flash color at the start
static const uint32_t FLASH_MS = 1400;
static uint32_t s_flash_tile_col[ASSET_COUNT], s_flash_price_col;
static int s_flash_price_asset = -1;  // asset whose flash is running on t_price

static void flash_tile_cb(void *obj, int32_t v) {
    for (int a = 0; a < ASSET_COUNT; ++a)
        if (d_tiles[a].card == obj)
            lv_obj_set_style_bg_color((lv_obj_t *)obj, lv_color_mix(lv_color_hex(s_flash_tile_col[a]), lv_color_hex(C_CARD), (uint8_t)v), 0);
}
static void flash_price_cb(void *obj, int32_t v) {
    lv_obj_set_style_text_color((lv_obj_t *)obj, lv_color_mix(lv_color_hex(s_flash_price_col), lv_color_hex(C_TX), (uint8_t)v), 0);
}
static void flash_start(lv_obj_t *obj, lv_anim_exec_xcb_t cb) {
    lv_anim_del(obj, cb);
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, obj);
    lv_anim_set_exec_cb(&an, cb);
    lv_anim_set_values(&an, FLASH_PEAK_OPA, 0);  // ends at exactly the base color (mix 0)
    lv_anim_set_time(&an, FLASH_MS);
    lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
    lv_anim_start(&an);
}
static void flash_price_stop() {
    s_flash_price_asset = -1;
    lv_anim_del(t_price, flash_price_cb);
    lv_obj_set_style_text_color(t_price, lv_color_hex(C_TX), 0);
}

// Price-drop alert: full-screen red, pulsing, for a few seconds. Tap to dismiss.
// Pulses between two solid reds (stays opaque so the dashboard never bleeds through).
static bool s_alert_rise = false;  // green "rise" alert instead of the red drop one
static lv_obj_t *s_alert_title;
static void alert_pulse_cb(void *obj, int32_t v) {
    uint32_t hi = s_alert_rise ? 0x16a34a : 0xdc2626, lo = s_alert_rise ? 0x14532d : 0x7f1d1d;
    lv_obj_set_style_bg_color((lv_obj_t *)obj, lv_color_mix(lv_color_hex(hi), lv_color_hex(lo), (uint8_t)v), 0);
}
static void alert_tap_cb(lv_event_t *) { lv_anim_del(s_alert, alert_pulse_cb); lv_obj_add_flag(s_alert, LV_OBJ_FLAG_HIDDEN); s_alert_until = 0; }

static void build_alert() {
    s_alert = box(lv_scr_act());
    lv_obj_set_size(s_alert, W, H);
    lv_obj_set_style_bg_color(s_alert, lv_color_hex(0xb91c1c), 0);
    lv_obj_set_style_bg_opa(s_alert, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_alert, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_alert, alert_tap_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_flex_flow(s_alert, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_alert, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_alert, 8, 0);
    s_alert_title = label(s_alert, FS(22), 0xffffff, "");
    lv_obj_set_style_text_letter_space(s_alert_title, 2, 0);
    s_alert_coin = label(s_alert, FS(32), 0xffffff, "");
    s_alert_pct = label(s_alert, &lv_font_montserrat_48, 0xffffff, "");
    s_alert_price = label(s_alert, FS(20), 0xfee2e2, "");
    lv_obj_add_flag(s_alert, LV_OBJ_FLAG_HIDDEN);
}

void ui_init(ui_clock_fn now_ms) {
    s_now = now_ms;
    W = lv_disp_get_hor_res(NULL);
    H = lv_disp_get_ver_res(NULL);
    s_landscape = W > H;
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_tv = lv_tileview_create(scr);
    lv_obj_set_size(s_tv, W, H);
    lv_obj_set_style_bg_opa(s_tv, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(s_tv, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(s_tv, LV_OBJ_FLAG_SCROLLABLE);  // pages turn by tapping, not swiping
    build_dashboard(make_tile(0));
    build_detail(make_tile(1));
    build_distribution(make_tile(2));
    build_market(make_tile(3));
    build_setup();

    s_toast = box(scr);
    lv_obj_set_size(s_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_toast, lv_color_hex(C_CARD2), 0);
    lv_obj_set_style_radius(s_toast, 12, 0);
    lv_obj_set_style_pad_hor(s_toast, 16, 0);
    lv_obj_set_style_pad_ver(s_toast, 10, 0);
    label(s_toast, FS(16), C_TX, "");
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -34);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    build_alert();
    build_lock();    // above the alert: nothing of the portfolio shows through while locked
    build_splash();  // last: on top of everything; visible until ui_show_splash(false)
}

// ── render ──────────────────────────────────────────────────────────────────
static bool any_price() {
    for (auto &a : s_st.assets) if (a.price_ok) return true;
    return false;
}

static bool any_balance() {
    for (int a = 0; a < ASSET_COUNT; ++a)
        for (int i = 0; i < s_cfg.wallet_count[a]; ++i)
            if (s_st.assets[a].wallets[i].ever_ok) return true;
    return false;
}

static void render_dashboard() {
    char b[40];
    bool have = any_price() && any_balance();
    double total = portfolio_total(s_st), prev = portfolio_total_prev24(s_st);
    if (have) money(total, 2, b, sizeof b); else snprintf(b, sizeof b, "--");
    lv_label_set_text(d_total, b);
    // Second currency: hidden when off, same as the currency on screen, or its rate is unknown.
    bool show2 = have && s_cfg.currency2 < FIAT_COUNT && s_cfg.currency2 != shown_fiat() && s_st.fx2_ok && s_st.fx2 > 0;
    if (show2) {
        double v2 = total * s_st.fx2;
        fmt_money(v2, fabs(v2) < 100 ? 2 : 0, fiat_prefix((Fiat)s_cfg.currency2), b, sizeof b);
        lv_label_set_text(d_total2, b);
        lv_obj_clear_flag(d_total2, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(d_total2, LV_OBJ_FLAG_HIDDEN);
    }
    snprintf(b, sizeof b, "Valor total (%s)", fiat_code(shown_fiat()));
    lv_label_set_text(d_total_title, b);
    set_pill(d_pill, d_pill_lbl, prev > 0 ? (total / prev - 1) * 100 : 0, have && prev > 0);

    // portfolio series = sum(close_i * current balance)
    static float series[CW_CHART_MAX];
    int n = CW_CHART_MAX;
    bool ok = have;
    for (int a = 0; a < ASSET_COUNT; ++a) {
        if (s_st.assets[a].balance <= 0) continue;
        int an = s_st.assets[a].chart_n[s_dash_range];
        if (an < 2) ok = false;
        if (an < n) n = an;
    }
    if (ok) {
        for (int i = 0; i < n; ++i) {
            series[i] = 0;
            for (int a = 0; a < ASSET_COUNT; ++a) {
                const AssetState &as = s_st.assets[a];
                if (as.balance <= 0) continue;
                int off = as.chart_n[s_dash_range] - n;  // align right (latest)
                series[i] += as.chart[s_dash_range][off + i] * as.balance;
            }
        }
    }
    float first = ok ? series[0] : 0, last = ok ? series[n - 1] : 0;
    fill_chart(d_chart, d_ser, d_max, d_min, series, ok ? n : 0, last >= first ? C_UP : C_DN);

    for (int a = 0; a < ASSET_COUNT; ++a) {
        const AssetState &as = s_st.assets[a];
        double v = asset_value(s_st, (Asset)a);
        double share = total > 0 ? v / total : 0;
        lv_obj_set_flex_grow(d_alloc[a], (uint8_t)LV_CLAMP(0, share * 200 + 0.5, 200));
        if (share * 200 < 0.5) lv_obj_add_flag(d_alloc[a], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(d_alloc[a], LV_OBJ_FLAG_HIDDEN);
        Tile &tl = d_tiles[a];
        bool has_wallet = s_cfg.wallet_count[a] > 0;
        if (has_wallet && as.price_ok) money(v, 0, b, sizeof b); else snprintf(b, sizeof b, "--");
        lv_label_set_text(tl.value, b);
        char amt[24];
        fmt_amount(as.balance, amt, sizeof amt);
        snprintf(b, sizeof b, has_wallet ? "%s %s" : "sin wallet", amt, asset_symbol((Asset)a));
        lv_label_set_text(tl.amount, b);
        snprintf(b, sizeof b, "%.0f%%", share * 100);
        lv_label_set_text(tl.pct, total > 0 ? b : "");
        set_chg_label(tl.chg, as.change_pct, as.price_ok);
    }
    lv_obj_t *bar = lv_obj_get_parent(d_alloc[0]);
    if (total > 0) lv_obj_clear_flag(bar, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
}

static void render_detail() {
    char b[96], amt[24];
    if (s_flash_price_asset >= 0 && s_flash_price_asset != s_det_asset) flash_price_stop();  // don't tint another coin's price
    Asset a = s_det_asset;
    const AssetState &as = s_st.assets[a];
    snprintf(b, sizeof b, "%s", asset_name(a));
    for (char *p = b; *p; ++p) if (*p >= 'a' && *p <= 'z') *p -= 32;
    lv_label_set_text(s_hdr[1].title, b);
    lv_obj_set_style_bg_color(t_icon, lv_color_hex(ASSET_COL[a]), 0);
    lv_label_set_text(t_icon_lbl, ASSET_GLYPH[a]);

    double total = portfolio_total(s_st), v = asset_value(s_st, a);
    bool has_wallet = s_cfg.wallet_count[a] > 0;
    if (has_wallet && as.price_ok) money(v, 2, b, sizeof b); else snprintf(b, sizeof b, "--");
    lv_label_set_text(t_value, b);
    fmt_amount(as.balance, amt, sizeof amt);
    if (!has_wallet) snprintf(b, sizeof b, "Sin wallet %s configurada", asset_symbol(a));
    else if (as.staked > 0) {
        char st[24];
        fmt_amount(as.staked, st, sizeof st);
        snprintf(b, sizeof b, "%s %s (%s en staking)  -  %.1f%%", amt, asset_symbol(a), st, total > 0 ? v / total * 100 : 0);
    } else snprintf(b, sizeof b, "%s %s  -  %.1f%% de la cartera", amt, asset_symbol(a), total > 0 ? v / total * 100 : 0);
    lv_label_set_text(t_amount, b);
    if (as.price_ok) money(as.price, 2, b, sizeof b); else snprintf(b, sizeof b, "--");
    lv_label_set_text(t_price, b);
    set_pill(t_pill, t_pill_lbl, as.change_pct, as.price_ok);
    fill_chart(t_chart, t_ser, t_max, t_min, as.chart[s_det_range], as.chart_n[s_det_range], ASSET_COL[a]);
    if (as.price_ok) {
        char hi[20], lo[20];
        int dec = -1;  // auto, on the converted value
        money(as.high24, dec, hi, sizeof hi, false);  // currency prefix once, on the low end
        money(as.low24, dec, lo, sizeof lo);
        snprintf(b, sizeof b, "24h  #f1f5f9 %s - %s#", lo, hi);
        lv_label_set_text(t_hilo, b);
    } else {
        lv_label_set_text(t_hilo, "");
    }
}

static void render_distribution() {
    char b[48];
    double total = portfolio_total(s_st), prev = portfolio_total_prev24(s_st);
    bool have = any_price() && any_balance() && total > 0;
    if (have) money(total, 0, b, sizeof b); else snprintf(b, sizeof b, "--");
    lv_label_set_text(p_total, b);
    if (have && prev > 0) {
        double pct = (total / prev - 1) * 100;
        fmt_pct(pct, b, sizeof b);
        strncat(b, " 24h", sizeof b - strlen(b) - 1);
        lv_label_set_text(p_total_chg, b);
        lv_obj_set_style_text_color(p_total_chg, lv_color_hex(pct >= 0 ? C_UP : C_DN), 0);
    } else {
        lv_label_set_text(p_total_chg, "");
    }
    double start = 0;
    for (int a = 0; a < ASSET_COUNT; ++a) {
        double v = asset_value(s_st, (Asset)a), share = have ? v / total : 0;
        int s = (int)(start * 360 + 0.5), e = (int)((start + share) * 360 + 0.5);
        if (share > 0.004 && e - s > 2) lv_arc_set_angles(p_arc[a], s + 1, e - 1);  // 2deg gap between slices
        else lv_arc_set_angles(p_arc[a], 0, 0);
        start += share;
        snprintf(b, sizeof b, "%.1f%%", share * 100);
        lv_label_set_text(p_leg_pct[a], have ? b : "--");
        char usd[20], chg[16];
        money(v, 0, usd, sizeof usd);
        const AssetState &as = s_st.assets[a];
        fmt_pct(as.change_pct, chg, sizeof chg);
        snprintf(b, sizeof b, "%s   #%06x %s#", usd, (unsigned)(as.change_pct >= 0 ? C_UP : C_DN), chg);
        lv_label_set_recolor(p_leg_val[a], true);
        lv_label_set_text(p_leg_val[a], as.price_ok ? b : "--");

        // wallet list
        static char wl[320];
        wl[0] = 0;
        int cnt = s_cfg.wallet_count[a];
        if (cnt == 0) snprintf(wl, sizeof wl, "#5b6676 Sin configurar#");
        int shown = s_landscape ? 2 : 2;
        for (int i = 0; i < cnt && i < shown; ++i) {
            const WalletState &w = as.wallets[i];
            char sa[24], am[24], line[96];
            shorten_address(s_cfg.wallets[a][i].address, sa, sizeof sa);
            fmt_amount(w.balance, am, sizeof am);
            const char *lbl = s_cfg.wallets[a][i].label[0] ? s_cfg.wallets[a][i].label : sa;
            if (w.ok || w.ever_ok)
                snprintf(line, sizeof line, "%s%.10s  #94a3b8 %s#%s", i ? "\n" : "", lbl, am, w.ok ? "" : " #f87171 !#");
            else if (w.err[0])
                snprintf(line, sizeof line, "%s%.10s  #f87171 error#", i ? "\n" : "", lbl);
            else
                snprintf(line, sizeof line, "%s%.10s  #5b6676 ...#", i ? "\n" : "", lbl);
            strncat(wl, line, sizeof wl - strlen(wl) - 1);
        }
        if (cnt > shown) {
            char more[24];
            snprintf(more, sizeof more, "\n#5b6676 +%d mas#", cnt - shown);
            strncat(wl, more, sizeof wl - strlen(wl) - 1);
        }
        lv_label_set_text(p_wallet_lbl[a], wl);
    }
}

static void render_market() {
    char b[48];
    for (int a = 0; a < ASSET_COUNT; ++a) {
        const AssetState &as = s_st.assets[a];
        MarketRow &m = m_rows[a];
        if (as.price_ok) money(as.price, 2, b, sizeof b); else snprintf(b, sizeof b, "--");
        lv_label_set_text(m.price, b);
        if (as.price_ok) {
            char p[16];
            fmt_pct(as.change_pct, p, sizeof p);
            snprintf(b, sizeof b, "%s %s  24h", as.change_pct >= 0 ? LV_SYMBOL_UP : LV_SYMBOL_DOWN, p);
            lv_label_set_text(m.chg, b);
            lv_obj_set_style_text_color(m.chg, lv_color_hex(as.change_pct >= 0 ? C_UP : C_DN), 0);
            char hi[20], lo[20];
            money(as.high24, -1, hi, sizeof hi, false);
            money(as.low24, -1, lo, sizeof lo);
            snprintf(b, sizeof b, "%s - %s", lo, hi);
            lv_label_set_text(m.hilo, b);
        } else {
            lv_label_set_text(m.chg, "");
            lv_label_set_text(m.hilo, "");
        }
        const float *v = as.chart[RANGE_24H];
        int n = as.chart_n[RANGE_24H];
        if (n < 2) {
            lv_chart_set_point_count(m.spark, 2);
            lv_chart_set_all_value(m.spark, m.ser, LV_CHART_POINT_NONE);
            continue;
        }
        float mn = v[0], mx = v[0];
        for (int i = 1; i < n; ++i) { if (v[i] < mn) mn = v[i]; if (v[i] > mx) mx = v[i]; }
        float span = mx - mn > 0 ? mx - mn : 1;
        lv_chart_set_point_count(m.spark, n);
        for (int i = 0; i < n; ++i) m.ser->y_points[i] = (lv_coord_t)(50 + (v[i] - mn) / span * 900);
        lv_chart_set_series_color(m.spark, m.ser, lv_color_hex(v[n - 1] >= v[0] ? C_UP : C_DN));
        lv_chart_refresh(m.spark);
    }
}

void ui_render(const PortfolioState &s, const CwConfig &cfg) {
    s_st = s;
    s_cfg = cfg;
    s_have_state = true;
    render_dashboard();
    render_detail();
    render_distribution();
    render_market();
    render_lock();
    ui_tick();
}

static void fmt_ago(uint32_t ms, char *b, size_t n) {
    uint32_t s = ms / 1000;
    if (s < 60) snprintf(b, n, "hace %us", (unsigned)s);
    else snprintf(b, n, "hace %u min", (unsigned)(s / 60));
}

void ui_tick() {
    if (!s_have_state) return;
    uint32_t now = s_now ? s_now() : 0;
    char clock[16] = "--:--", st[48], foot[96];
    time_t t = time(nullptr);
    struct tm tmv;
    if (t > 1700000000 && localtime_r(&t, &tmv)) strftime(clock, sizeof clock, "%H:%M", &tmv);

    const char *net = "";
    uint32_t net_col = C_DIM;
    switch (s_st.phase) {
        case NET_ONLINE: net = s_st.fetching ? LV_SYMBOL_REFRESH : LV_SYMBOL_WIFI; net_col = C_UP; break;
        case NET_CONNECTING: net = LV_SYMBOL_WIFI; net_col = C_TX2; break;
        case NET_OFFLINE: net = LV_SYMBOL_WARNING; net_col = C_DN; break;
        default: net = LV_SYMBOL_USB; break;
    }
    snprintf(st, sizeof st, "#%06x %s#  %s", (unsigned)net_col, net, clock);

    char batt[24] = "";
    if (s_batt_pct >= 0) {
        const char *sym = s_batt_chg ? LV_SYMBOL_CHARGE
                        : s_batt_pct > 80 ? LV_SYMBOL_BATTERY_FULL
                        : s_batt_pct > 55 ? LV_SYMBOL_BATTERY_3
                        : s_batt_pct > 30 ? LV_SYMBOL_BATTERY_2
                        : s_batt_pct > 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
        if (s_batt_onbat || s_batt_chg) snprintf(batt, sizeof batt, "%d%% %s", s_batt_pct, sym);
        else snprintf(batt, sizeof batt, LV_SYMBOL_USB);
    }
    for (int i = 0; i < PAGE_COUNT; ++i) {
        lv_label_set_recolor(s_hdr[i].status, true);
        lv_label_set_text(s_hdr[i].status, st);
        lv_label_set_text(s_hdr[i].batt, batt);
        lv_obj_align_to(s_hdr[i].status, s_hdr[i].batt, LV_ALIGN_OUT_LEFT_MID, batt[0] ? -10 : 0, 0);
    }

    if (s_st.phase == NET_CONNECTING) snprintf(foot, sizeof foot, "Conectando a WiFi...");
    else if (s_st.phase == NET_OFFLINE) snprintf(foot, sizeof foot, "Sin conexion WiFi - reintentando");
    else if (s_st.fetching && !s_st.balances_at_ms) snprintf(foot, sizeof foot, "Leyendo saldos on-chain...");
    else if (s_st.balances_at_ms) {
        char ago[24];
        fmt_ago(now - s_st.balances_at_ms, ago, sizeof ago);
        int32_t left = (int32_t)(s_st.next_balances_ms - now);
        if (s_st.fetching) snprintf(foot, sizeof foot, "Saldos %s  -  actualizando...", ago);
        else if (left > 0) snprintf(foot, sizeof foot, "Saldos %s  -  proximo en %d:%02d", ago, (int)(left / 60000), (int)(left / 1000 % 60));
        else snprintf(foot, sizeof foot, "Saldos %s", ago);
    } else snprintf(foot, sizeof foot, "Esperando datos...");
    for (int i = 0; i < PAGE_COUNT; ++i) lv_label_set_text(s_footer[i], foot);

    // Dashboard: time to the next price round and the next balance round (white values).
    char nx[96] = "";
    if (s_st.phase == NET_ONLINE) {
        char pc[12], bc[12];
        if (s_st.next_prices_ms) {
            fmt_countdown((int32_t)(s_st.next_prices_ms - now), pc, sizeof pc);
            snprintf(nx, sizeof nx, LV_SYMBOL_REFRESH "  Precio #f1f5f9 %s#", pc);
        }
        if (s_st.next_prices_ms && s_st.balances_at_ms && config_total_wallets(s_cfg) > 0) {
            fmt_countdown((int32_t)(s_st.next_balances_ms - now), bc, sizeof bc);  // not `fetching`: chart rounds set it too
            size_t l = strlen(nx);
            snprintf(nx + l, sizeof nx - l, "   Saldos #f1f5f9 %s#", bc);
        }
    }
    lv_label_set_text(d_next, nx);

    if (s_alert_until && (int32_t)(now - s_alert_until) > 0) alert_tap_cb(nullptr);
    if (s_toast_until && (int32_t)(now - s_toast_until) > 0) {
        lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
        s_toast_until = 0;
    }
}

void ui_set_battery(int pct, bool charging, bool on_battery) {
    s_batt_pct = pct;
    s_batt_chg = charging;
    s_batt_onbat = on_battery;
}

void ui_set_refresh_cb(void (*cb)()) { s_refresh_cb = cb; }

void ui_show_price_alert(Asset a, double pct, uint8_t window_h, uint32_t ms) {
    char b[48];
    s_alert_rise = pct > 0;
    lv_label_set_text(s_alert_title, s_alert_rise ? LV_SYMBOL_UP "  SUBA DE PRECIO" : LV_SYMBOL_WARNING "  CAIDA DE PRECIO");
    lv_obj_set_style_text_color(s_alert_price, lv_color_hex(s_alert_rise ? 0xdcfce7 : 0xfee2e2), 0);
    lv_label_set_text(s_alert_coin, asset_name(a));
    snprintf(b, sizeof b, "%+.1f%%", pct);
    lv_label_set_text(s_alert_pct, b);
    char p[24];
    money(s_st.assets[a].price, 2, p, sizeof p);
    snprintf(b, sizeof b, "%s  -  en %u h", p, (unsigned)window_h);
    lv_label_set_text(s_alert_price, b);
    lv_obj_clear_flag(s_alert, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_alert);
    if (!lv_obj_has_flag(s_splash, LV_OBJ_FLAG_HIDDEN)) lv_obj_move_foreground(s_splash);
    lv_anim_t an;
    lv_anim_init(&an);
    lv_anim_set_var(&an, s_alert);
    lv_anim_set_exec_cb(&an, alert_pulse_cb);
    lv_anim_set_values(&an, 0, 255);
    lv_anim_set_time(&an, 450);
    lv_anim_set_playback_time(&an, 450);
    lv_anim_set_repeat_count(&an, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&an);
    s_alert_until = (s_now ? s_now() : 0) + ms;
}

void ui_flash_price(Asset a, PriceMove m) {
    if (m == MOVE_NONE || a >= ASSET_COUNT) return;
    uint32_t col = m == MOVE_UP ? C_UP : m == MOVE_DOWN ? C_FLASH_DN : C_DN;
    s_flash_tile_col[a] = col;
    flash_start(d_tiles[a].card, flash_tile_cb);
    if (a == s_det_asset) {
        s_flash_price_col = col;
        s_flash_price_asset = a;
        flash_start(t_price, flash_price_cb);
    }
}

void ui_show_lock(bool locked, bool show_prices) {
    if (!locked) { lv_obj_add_flag(s_lock, LV_OBJ_FLAG_HIDDEN); return; }
    if (show_prices) lv_obj_clear_flag(s_lock_prices, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_lock_prices, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_lock, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_lock);
    if (!lv_obj_has_flag(s_splash, LV_OBJ_FLAG_HIDDEN)) lv_obj_move_foreground(s_splash);
}

void ui_show_splash(bool show) {
    if (show) { lv_obj_clear_flag(s_splash, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(s_splash); }
    else lv_obj_add_flag(s_splash, LV_OBJ_FLAG_HIDDEN);
}

void ui_show_setup(bool show, const char *device_id) {
    if (show) {
        char b[64];
        snprintf(b, sizeof b, "Dispositivo: %s", device_id ? device_id : "");
        lv_label_set_text(s_setup_id, b);
        lv_obj_clear_flag(s_setup, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_setup);
    } else {
        lv_obj_add_flag(s_setup, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_toast(const char *msg) {
    lv_label_set_text(lv_obj_get_child(s_toast, 0), msg);
    lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_toast);
    s_toast_until = (s_now ? s_now() : 0) + 2500;
}

void ui_goto_page(int page) {
    if (page < 0 || page >= PAGE_COUNT) return;
    s_page = page;
    lv_obj_set_tile_id(s_tv, page, 0, LV_ANIM_OFF);
}

static uint32_t s_bench_frames, s_bench_frame_max;
static void bench_monitor(lv_disp_drv_t *, uint32_t ms, uint32_t) {
    ++s_bench_frames;
    if (ms > s_bench_frame_max) s_bench_frame_max = ms;
}

void ui_bench(UiBench &b) {
    memset(&b, 0, sizeof b);
    lv_disp_drv_t *drv = lv_disp_get_default()->driver;
    int page0 = s_page;
    // Whole-screen redraws.
    uint32_t total = 0;
    for (int i = 0; i < 10; ++i) {
        lv_obj_invalidate(lv_scr_act());
        uint32_t t0 = lv_tick_get();
        lv_refr_now(NULL);
        uint32_t dt = lv_tick_elaps(t0);
        total += dt;
        if (dt > b.full_max_ms) b.full_max_ms = dt;
    }
    b.full_avg_ms = total / 10;
    // Page turns (what a tap costs until the new page is on the panel).
    for (int p = 0; p < PAGE_COUNT && p < 4; ++p) {
        int to = (page0 + 1 + p) % PAGE_COUNT;
        uint32_t t0 = lv_tick_get();
        ui_goto_page(to);
        lv_refr_now(NULL);
        b.page_ms[to] = lv_tick_elaps(t0);
    }
    ui_goto_page(page0);
    lv_refr_now(NULL);
    // Drop alert pulsing for 2 s: frames reaching the panel.
    void (*mon)(lv_disp_drv_t *, uint32_t, uint32_t) = drv->monitor_cb;
    drv->monitor_cb = bench_monitor;
    s_bench_frames = s_bench_frame_max = 0;
    ui_show_price_alert(BTC, -5.0, 6, 60000);
    uint32_t t0 = lv_tick_get();
    while (lv_tick_elaps(t0) < 2000) lv_timer_handler();
    b.alert_fps = s_bench_frames / 2;
    b.alert_frame_max_ms = s_bench_frame_max;
    drv->monitor_cb = mon;
    t0 = lv_tick_get();
    alert_tap_cb(nullptr);
    lv_refr_now(NULL);
    b.alert_close_ms = lv_tick_elaps(t0);
}

void ui_select_asset(Asset a) {
    s_det_asset = a;
    lv_btnmatrix_set_btn_ctrl(t_sel, a, LV_BTNMATRIX_CTRL_CHECKED);
    if (s_have_state) render_detail();
}
