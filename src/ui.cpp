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
static ChartRange s_dash_range = RANGE_7D, s_det_range = RANGE_7D;
static Asset s_det_asset = BTC;

// ── widgets ─────────────────────────────────────────────────────────────────
struct Header { lv_obj_t *title, *status, *batt; };
static Header s_hdr[3];
static lv_obj_t *s_tv, *s_footer[3];

// dashboard
static lv_obj_t *d_total, *d_pill, *d_pill_lbl, *d_chart, *d_max, *d_min, *d_alloc[ASSET_COUNT], *d_range;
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
static lv_obj_t *s_setup, *s_setup_id, *s_toast;
static uint32_t s_toast_until = 0;
static int s_batt_pct = -1;
static bool s_batt_chg = false, s_batt_onbat = false;

// ── small helpers ───────────────────────────────────────────────────────────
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
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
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
    lv_chart_set_div_line_count(c, 4, 0);
    lv_chart_set_type(c, LV_CHART_TYPE_LINE);
    lv_chart_set_range(c, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    lv_obj_set_style_size(c, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(c, 3, LV_PART_ITEMS);
    lv_obj_clear_flag(c, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
    *ser = lv_chart_add_series(c, lv_color_hex(C_UP), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_add_event_cb(c, chart_area_cb, LV_EVENT_DRAW_PART_BEGIN, NULL);
    *max_lbl = label(c, &lv_font_montserrat_12, C_TX2);
    *min_lbl = label(c, &lv_font_montserrat_12, C_TX2);
    lv_obj_add_flag(*max_lbl, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(*min_lbl, LV_OBJ_FLAG_IGNORE_LAYOUT);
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
    fmt_usd(mx, mx < 100 ? 2 : 0, b, sizeof b);
    lv_label_set_text(mx_l, b);
    lv_obj_update_layout(mx_l);
    lv_coord_t lw = lv_obj_get_width(mx_l);
    lv_coord_t x = LV_CLAMP(0, xpos(imx) - lw / 2, cw - lw);
    lv_obj_set_pos(mx_l, x, -16);
    fmt_usd(mn, mn < 100 ? 2 : 0, b, sizeof b);
    lv_label_set_text(mn_l, b);
    lv_obj_update_layout(mn_l);
    lw = lv_obj_get_width(mn_l);
    x = LV_CLAMP(0, xpos(imn) - lw / 2, cw - lw);
    lv_obj_set_pos(mn_l, x, lv_obj_get_content_height(c) + 1);
}

static Header make_header(lv_obj_t *tile, const char *title) {
    Header h;
    lv_obj_t *row = box(tile);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 22);
    h.title = label(row, &lv_font_montserrat_14, C_TX2, title);
    lv_obj_set_style_text_letter_space(h.title, 1, 0);
    lv_obj_align(h.title, LV_ALIGN_LEFT_MID, 0, 0);
    h.batt = label(row, &lv_font_montserrat_14, C_TX2, "");
    lv_obj_align(h.batt, LV_ALIGN_RIGHT_MID, 0, 0);
    h.status = label(row, &lv_font_montserrat_14, C_DIM, "");
    lv_obj_align_to(h.status, h.batt, LV_ALIGN_OUT_LEFT_MID, -10, 0);
    return h;
}

static lv_obj_t *make_footer(lv_obj_t *tile, int page) {
    lv_obj_t *row = box(tile);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 18);
    lv_obj_t *l = label(row, &lv_font_montserrat_12, C_DIM, "");
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *dots = flex(row, LV_FLEX_FLOW_ROW, 5);
    lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(dots, LV_ALIGN_RIGHT_MID, 0, 0);
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *d = box(dots);
        lv_obj_set_size(d, i == page ? 16 : 6, 6);
        lv_obj_set_style_radius(d, 3, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(i == page ? C_TX2 : 0x2a3240), 0);
    }
    return l;
}

static lv_obj_t *make_tile(int col) {
    lv_obj_t *t = lv_tileview_add_tile(s_tv, col, 0, (lv_dir_t)((col > 0 ? LV_DIR_LEFT : 0) | (col < 2 ? LV_DIR_RIGHT : 0)));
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
    if (id < RANGE_COUNT) { s_dash_range = (ChartRange)id; render_dashboard(); }
}
static void on_det_range(lv_event_t *e) {
    uint16_t id = lv_btnmatrix_get_selected_btn(lv_event_get_target(e));
    if (id < RANGE_COUNT) { s_det_range = (ChartRange)id; render_detail(); }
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
static const char *RANGE_MAP[] = {"24H", "7D", "30D", ""};
static const char *ASSET_MAP[] = {"BTC", "ETH", "SOL", ""};

static void build_dashboard(lv_obj_t *t) {
    s_hdr[0] = make_header(t, "CRYPTO WALLET");
    spacer(t, 8);
    label(t, &lv_font_montserrat_14, C_TX2, "Valor total (USD)");
    d_total = label(t, s_landscape ? &lv_font_montserrat_48 : &lv_font_montserrat_46, C_TX, "--");
    lv_obj_add_flag(d_total, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(d_total, on_refresh, LV_EVENT_LONG_PRESSED, NULL);

    lv_obj_t *row = box(t);
    lv_obj_set_size(row, lv_pct(100), 32);
    lv_obj_t *pr = flex(row, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_flex_align(pr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(pr, LV_ALIGN_LEFT_MID, 0, 0);
    d_pill = pill(pr, &d_pill_lbl, &lv_font_montserrat_16);
    label(pr, &lv_font_montserrat_14, C_DIM, "24 h");
    d_range = lv_btnmatrix_create(row);
    lv_btnmatrix_set_map(d_range, RANGE_MAP);
    style_segmented(d_range, &lv_font_montserrat_14);
    lv_obj_set_size(d_range, 150, 30);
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
            lv_obj_t *ic = icon(tl.card, (Asset)a, 22, &lv_font_montserrat_12);
            lv_obj_align(ic, LV_ALIGN_TOP_LEFT, 0, 0);
            lv_obj_t *sym = label(tl.card, &lv_font_montserrat_16, C_TX, asset_symbol((Asset)a));
            lv_obj_align(sym, LV_ALIGN_TOP_LEFT, 30, 2);
            tl.pct = label(tl.card, &lv_font_montserrat_12, C_DIM, "");
            lv_obj_align(tl.pct, LV_ALIGN_TOP_RIGHT, 0, 4);
            tl.value = label(tl.card, &lv_font_montserrat_22, C_TX, "--");
            lv_obj_align(tl.value, LV_ALIGN_LEFT_MID, 0, 6);
            tl.amount = label(tl.card, &lv_font_montserrat_12, C_TX2, "");
            lv_obj_align(tl.amount, LV_ALIGN_BOTTOM_LEFT, 0, 0);
            tl.chg = label(tl.card, &lv_font_montserrat_12, C_DIM, "");
            lv_obj_align(tl.chg, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
        } else {
            lv_obj_set_size(tl.card, lv_pct(100), 62);
            lv_obj_t *ic = icon(tl.card, (Asset)a, 38, &lv_font_montserrat_18);
            lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_t *nm = label(tl.card, &lv_font_montserrat_18, C_TX, asset_name((Asset)a));
            lv_obj_align(nm, LV_ALIGN_TOP_LEFT, 50, 0);
            tl.amount = label(tl.card, &lv_font_montserrat_14, C_TX2, "");
            lv_obj_align(tl.amount, LV_ALIGN_BOTTOM_LEFT, 50, 0);
            tl.value = label(tl.card, &lv_font_montserrat_20, C_TX, "--");
            lv_obj_align(tl.value, LV_ALIGN_TOP_RIGHT, 0, 0);
            tl.chg = label(tl.card, &lv_font_montserrat_14, C_DIM, "");
            lv_obj_align(tl.chg, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
            tl.pct = label(tl.card, &lv_font_montserrat_14, C_DIM, "");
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
    style_segmented(t_sel, &lv_font_montserrat_12);
    lv_obj_set_size(t_sel, 150, 22);
    lv_obj_align(t_sel, LV_ALIGN_CENTER, s_landscape ? 0 : 10, 0);
    lv_btnmatrix_set_btn_ctrl(t_sel, s_det_asset, LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(t_sel, on_det_asset, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(s_hdr[1].status, LV_OBJ_FLAG_HIDDEN);
    spacer(t, 12);

    lv_obj_t *row = box(t);
    lv_obj_set_size(row, lv_pct(100), s_landscape ? 84 : 128);
    t_icon = icon(row, BTC, 56, &lv_font_montserrat_28, &t_icon_lbl);
    lv_obj_align(t_icon, LV_ALIGN_TOP_LEFT, 0, 12);
    lv_obj_t *col = flex(row, LV_FLEX_FLOW_COLUMN, 0);
    lv_obj_align(col, LV_ALIGN_TOP_LEFT, 72, 0);
    label(col, &lv_font_montserrat_14, C_TX2, "Tu posicion");
    t_value = label(col, &lv_font_montserrat_38, C_TX, "--");
    t_amount = label(col, &lv_font_montserrat_14, C_TX2, "");
    lv_obj_t *pc = flex(row, s_landscape ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW, s_landscape ? 2 : 10);
    if (s_landscape) {
        lv_obj_set_flex_align(pc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_align(pc, LV_ALIGN_TOP_RIGHT, 0, 0);
    } else {
        lv_obj_set_flex_align(pc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_align(pc, LV_ALIGN_TOP_LEFT, 72, 92);
    }
    label(pc, &lv_font_montserrat_14, C_TX2, "Precio");
    t_price = label(pc, &lv_font_montserrat_24, C_TX, "--");
    t_pill = pill(pc, &t_pill_lbl, &lv_font_montserrat_14);

    t_chart = make_chart(t, &t_ser, &t_max, &t_min);
    lv_obj_set_width(t_chart, lv_pct(100));
    lv_obj_set_flex_grow(t_chart, 1);

    lv_obj_t *bot = box(t);
    lv_obj_set_size(bot, lv_pct(100), s_landscape ? 34 : 64);
    t_range = lv_btnmatrix_create(bot);
    lv_btnmatrix_set_map(t_range, RANGE_MAP);
    style_segmented(t_range, &lv_font_montserrat_14);
    lv_obj_set_size(t_range, 140, 30);
    lv_obj_align(t_range, s_landscape ? LV_ALIGN_LEFT_MID : LV_ALIGN_TOP_LEFT, 0, 0);
    lv_btnmatrix_set_btn_ctrl(t_range, s_det_range, LV_BTNMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(t_range, on_det_range, LV_EVENT_VALUE_CHANGED, NULL);
    t_hilo = label(bot, &lv_font_montserrat_14, C_TX2, "");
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
    label(center, &lv_font_montserrat_14, C_TX2, "Total");
    p_total = label(center, &lv_font_montserrat_26, C_TX, "--");
    p_total_chg = label(center, &lv_font_montserrat_14, C_DIM, "");

    lv_obj_t *leg = flex(row, LV_FLEX_FLOW_COLUMN, 16);
    lv_obj_set_flex_grow(leg, s_landscape ? 1 : 0);
    if (!s_landscape) lv_obj_set_width(leg, lv_pct(100));
    for (int a = 0; a < ASSET_COUNT; ++a) {
        lv_obj_t *it = box(leg);
        lv_obj_set_size(it, lv_pct(100), 40);
        lv_obj_t *ic = icon(it, (Asset)a, 32, &lv_font_montserrat_16);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
        p_leg_name[a] = label(it, &lv_font_montserrat_16, C_TX, asset_name((Asset)a));
        lv_obj_align(p_leg_name[a], LV_ALIGN_TOP_LEFT, 44, 0);
        p_leg_val[a] = label(it, &lv_font_montserrat_14, C_TX2, "");
        lv_obj_align(p_leg_val[a], LV_ALIGN_BOTTOM_LEFT, 44, 0);
        p_leg_pct[a] = label(it, &lv_font_montserrat_16, C_TX, "");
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
        lv_obj_t *h = label(c, &lv_font_montserrat_12, C_DIM, b);
        lv_obj_set_style_text_letter_space(h, 1, 0);
        p_wallet_lbl[a] = label(c, &lv_font_montserrat_12, C_TX, "");
        lv_label_set_recolor(p_wallet_lbl[a], true);
        lv_obj_set_style_text_line_space(p_wallet_lbl[a], 3, 0);
    }
    spacer(t, 6);
    s_footer[2] = make_footer(t, 2);
}

static void build_setup() {
    s_setup = box(lv_scr_act());
    lv_obj_set_size(s_setup, W, H);
    lv_obj_set_style_bg_opa(s_setup, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_setup, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_all(s_setup, 28, 0);
    lv_obj_set_flex_flow(s_setup, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_setup, 10, 0);
    lv_obj_t *icons = flex(s_setup, LV_FLEX_FLOW_ROW, 8);
    for (int a = 0; a < ASSET_COUNT; ++a) icon(icons, (Asset)a, 34, &lv_font_montserrat_18);
    spacer(s_setup, 4);
    label(s_setup, &lv_font_montserrat_32, C_TX, "Crypto Wallet");
    lv_obj_t *sub = label(s_setup, &lv_font_montserrat_16, C_TX2, "Configura el dispositivo desde tu computadora:");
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
        lv_obj_center(label(n, &lv_font_montserrat_14, C_TX, b));
        lv_obj_t *l = label(r, &lv_font_montserrat_18, C_TX, steps[i]);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, W - 56 - 42);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 42, 0);
    }
    lv_obj_t *g = box(s_setup);
    lv_obj_set_flex_grow(g, 1);
    s_setup_id = label(s_setup, &lv_font_montserrat_14, C_DIM, "");
    lv_obj_add_flag(s_setup, LV_OBJ_FLAG_HIDDEN);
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
    build_dashboard(make_tile(0));
    build_detail(make_tile(1));
    build_distribution(make_tile(2));
    build_setup();

    s_toast = box(scr);
    lv_obj_set_size(s_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_toast, lv_color_hex(C_CARD2), 0);
    lv_obj_set_style_radius(s_toast, 12, 0);
    lv_obj_set_style_pad_hor(s_toast, 16, 0);
    lv_obj_set_style_pad_ver(s_toast, 10, 0);
    label(s_toast, &lv_font_montserrat_16, C_TX, "");
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -34);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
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
    if (have) fmt_usd(total, 2, b, sizeof b); else snprintf(b, sizeof b, "$ --");
    lv_label_set_text(d_total, b);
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
        if (has_wallet && as.price_ok) fmt_usd(v, 0, b, sizeof b); else snprintf(b, sizeof b, "--");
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
    Asset a = s_det_asset;
    const AssetState &as = s_st.assets[a];
    snprintf(b, sizeof b, "%s", asset_name(a));
    for (char *p = b; *p; ++p) if (*p >= 'a' && *p <= 'z') *p -= 32;
    lv_label_set_text(s_hdr[1].title, b);
    lv_obj_set_style_bg_color(t_icon, lv_color_hex(ASSET_COL[a]), 0);
    lv_label_set_text(t_icon_lbl, ASSET_GLYPH[a]);

    double total = portfolio_total(s_st), v = asset_value(s_st, a);
    bool has_wallet = s_cfg.wallet_count[a] > 0;
    if (has_wallet && as.price_ok) fmt_usd(v, 2, b, sizeof b); else snprintf(b, sizeof b, "--");
    lv_label_set_text(t_value, b);
    fmt_amount(as.balance, amt, sizeof amt);
    if (!has_wallet) snprintf(b, sizeof b, "Sin wallet %s configurada", asset_symbol(a));
    else snprintf(b, sizeof b, "%s %s  -  %.1f%% de la cartera", amt, asset_symbol(a), total > 0 ? v / total * 100 : 0);
    lv_label_set_text(t_amount, b);
    if (as.price_ok) fmt_usd(as.price, 2, b, sizeof b); else snprintf(b, sizeof b, "--");
    lv_label_set_text(t_price, b);
    set_pill(t_pill, t_pill_lbl, as.change_pct, as.price_ok);
    fill_chart(t_chart, t_ser, t_max, t_min, as.chart[s_det_range], as.chart_n[s_det_range], ASSET_COL[a]);
    if (as.price_ok) {
        char hi[20], lo[20];
        int dec = as.price < 100 ? 2 : 0;
        fmt_usd(as.high24, dec, hi, sizeof hi);
        fmt_usd(as.low24, dec, lo, sizeof lo);
        snprintf(b, sizeof b, "24h  max #f1f5f9 %s#  min #f1f5f9 %s#", hi, lo);
        lv_label_set_text(t_hilo, b);
    } else {
        lv_label_set_text(t_hilo, "");
    }
}

static void render_distribution() {
    char b[48];
    double total = portfolio_total(s_st), prev = portfolio_total_prev24(s_st);
    bool have = any_price() && any_balance() && total > 0;
    if (have) fmt_usd(total, 0, b, sizeof b); else snprintf(b, sizeof b, "--");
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
        fmt_usd(v, 0, usd, sizeof usd);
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

void ui_render(const PortfolioState &s, const CwConfig &cfg) {
    s_st = s;
    s_cfg = cfg;
    s_have_state = true;
    render_dashboard();
    render_detail();
    render_distribution();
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
    for (int i = 0; i < 3; ++i) {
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
    for (int i = 0; i < 3; ++i) lv_label_set_text(s_footer[i], foot);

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

void ui_goto_page(int page) { lv_obj_set_tile_id(s_tv, page, 0, LV_ANIM_OFF); }

void ui_select_asset(Asset a) {
    s_det_asset = a;
    lv_btnmatrix_set_btn_ctrl(t_sel, a, LV_BTNMATRIX_CTRL_CHECKED);
    if (s_have_state) render_detail();
}
