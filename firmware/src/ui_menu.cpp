#include "ui_menu.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gif_manager.h"

namespace {

enum class MenuScreen : uint8_t {
    Closed = 0,
    Hub,
    Print,
    ConfirmCancel,
    Temp,
    Move,
    Extrude,
    System,
    ConfirmReboot,
    Settings,
    Info,
};

enum class HeaterSel : uint8_t {
    Nozzle = 0,
    Bed,
    Chamber,
};

// Adaptive light/dark palette tokens (kept in sync with ui.cpp)
bool       g_is_light      = false;
lv_color_t g_col_bg        = LV_COLOR_MAKE(0x00, 0x00, 0x00);
lv_color_t g_col_text      = LV_COLOR_MAKE(0xFF, 0xFF, 0xFF);
lv_color_t g_col_muted     = LV_COLOR_MAKE(0x94, 0xA3, 0xB8);
lv_color_t g_col_surface   = LV_COLOR_MAKE(0x18, 0x1D, 0x29);
lv_color_t g_col_divider   = LV_COLOR_MAKE(0x2E, 0x24, 0x26);
lv_color_t g_col_accent    = LV_COLOR_MAKE(0xC0, 0x2F, 0x30);
lv_color_t g_col_accent_dk = LV_COLOR_MAKE(0x30, 0x0C, 0x0C);
lv_color_t g_col_value     = LV_COLOR_MAKE(0xFF, 0xD1, 0x64);
lv_color_t g_col_bed       = LV_COLOR_MAKE(0x38, 0xBD, 0xF8);
lv_color_t g_col_ok        = LV_COLOR_MAKE(0x2E, 0xCC, 0x71);
lv_color_t g_col_warn      = LV_COLOR_MAKE(0xFF, 0x9F, 0x1C);
lv_color_t g_col_err       = LV_COLOR_MAKE(0xEF, 0x44, 0x44);
uint32_t   g_accent_hex    = 0xC02F30;
uint32_t   g_value_hex     = 0xFFD164;
uint32_t   g_bed_hex       = 0x38BDF8;

MenuScreen g_screen = MenuScreen::Closed;
UiActionCallback g_action_cb = nullptr;
UiConfigChangedCallback g_cfg_cb = nullptr;
DeviceConfig *g_cfg_ptr = nullptr;
DeviceConfig g_cfg_cache;
TelemetryState g_state_cache;
bool g_stale_cache = true;
uint32_t g_last_btn_ms = 0;
uint32_t g_last_repeat_ms = 0;

// Root menu container & decorative concentric bezel ring
lv_obj_t *g_root = nullptr;
lv_obj_t *g_ring = nullptr;

// Helper struct to re-theme circular icon+label medallions cleanly
struct MedallionRef {
    lv_obj_t *btn;
    lv_obj_t *icon;
    lv_obj_t *lbl;
    uint8_t   role;  // 0=accent, 1=bed, 2=value, 3=muted, 4=ok, 5=warn, 6=err, 7=solid_err
};

// Helper struct to re-theme rounded text pills cleanly
struct PillRef {
    lv_obj_t *btn;
    lv_obj_t *lbl;
    uint8_t   role;
};

constexpr size_t MAX_MEDALLIONS = 24;
constexpr size_t MAX_PILLS      = 24;
MedallionRef g_meds[MAX_MEDALLIONS];
size_t       g_med_count = 0;
PillRef      g_pills[MAX_PILLS];
size_t       g_pill_count = 0;

// --- Hub ---
lv_obj_t *g_hub_layer = nullptr;
lv_obj_t *g_hub_title = nullptr;

// --- Active Print Controls ---
lv_obj_t *g_prt_layer     = nullptr;
lv_obj_t *g_prt_arc       = nullptr;
lv_obj_t *g_prt_title     = nullptr;
lv_obj_t *g_prt_sub       = nullptr;
lv_obj_t *g_prt_btn_pause = nullptr;
lv_obj_t *g_prt_ico_pause = nullptr;
lv_obj_t *g_prt_lbl_pause = nullptr;

// --- Two-Step Cancel Confirmation ---
lv_obj_t *g_cancel_layer = nullptr;
lv_obj_t *g_cancel_title = nullptr;
lv_obj_t *g_cancel_sub   = nullptr;

// --- Temp (BTT circular dial style) ---
lv_obj_t *g_temp_layer   = nullptr;
lv_obj_t *g_temp_arc     = nullptr;
lv_obj_t *g_temp_tab_noz = nullptr;
lv_obj_t *g_temp_lbl_noz = nullptr;
lv_obj_t *g_temp_tab_bed = nullptr;
lv_obj_t *g_temp_lbl_bed = nullptr;
lv_obj_t *g_temp_tab_chm = nullptr;
lv_obj_t *g_temp_lbl_chm = nullptr;
lv_obj_t *g_temp_live    = nullptr;
lv_obj_t *g_temp_target  = nullptr;
HeaterSel g_heater = HeaterSel::Nozzle;
int16_t   g_pending_target = 0;
bool      g_temp_return_print = false;

// --- Move / Level ---
lv_obj_t *g_move_layer     = nullptr;
lv_obj_t *g_move_title     = nullptr;
lv_obj_t *g_move_btn_level = nullptr;
lv_obj_t *g_move_lbl_level = nullptr;
lv_obj_t *g_move_btn_mesh  = nullptr;

// --- Extrude ---
lv_obj_t *g_ext_layer      = nullptr;
lv_obj_t *g_ext_title      = nullptr;
lv_obj_t *g_ext_status     = nullptr;
lv_obj_t *g_ext_d10        = nullptr;
lv_obj_t *g_ext_lbl_d10    = nullptr;
lv_obj_t *g_ext_d25        = nullptr;
lv_obj_t *g_ext_lbl_d25    = nullptr;
lv_obj_t *g_ext_d50        = nullptr;
lv_obj_t *g_ext_lbl_d50    = nullptr;
lv_obj_t *g_ext_btn_ret    = nullptr;
lv_obj_t *g_ext_btn_ext    = nullptr;
lv_obj_t *g_ext_btn_unload = nullptr;
lv_obj_t *g_ext_btn_load   = nullptr;
int16_t   g_ext_dist = 25;

// --- System ---
lv_obj_t *g_sys_layer = nullptr;
lv_obj_t *g_sys_title = nullptr;

// --- Confirm Reboot ---
lv_obj_t *g_reboot_layer = nullptr;
lv_obj_t *g_reboot_title = nullptr;
lv_obj_t *g_reboot_sub   = nullptr;

// --- On-Device Settings ---
lv_obj_t *g_set_layer     = nullptr;
lv_obj_t *g_set_title     = nullptr;
lv_obj_t *g_set_bl_val    = nullptr;
lv_obj_t *g_set_lbl_rot   = nullptr;
lv_obj_t *g_set_lbl_gif   = nullptr;
lv_obj_t *g_set_lbl_sleep = nullptr;

// --- Device Info ---
lv_obj_t *g_info_layer = nullptr;
lv_obj_t *g_info_title = nullptr;
lv_obj_t *g_info_fw    = nullptr;
lv_obj_t *g_info_klip  = nullptr;
lv_obj_t *g_info_host  = nullptr;
lv_obj_t *g_info_link  = nullptr;
lv_obj_t *g_info_fs    = nullptr;

bool is_light_hex(uint32_t hex) {
    const uint32_t r = (hex >> 16) & 0xFFU;
    const uint32_t g = (hex >> 8) & 0xFFU;
    const uint32_t b = hex & 0xFFU;
    return ((r * 299U + g * 587U + b * 114U) / 1000U) >= 145U;
}

lv_color_t dim_hex(uint32_t hex, float scale) {
    const uint8_t r = static_cast<uint8_t>(((hex >> 16) & 0xFFU) * scale);
    const uint8_t g = static_cast<uint8_t>(((hex >> 8) & 0xFFU) * scale);
    const uint8_t b = static_cast<uint8_t>((hex & 0xFFU) * scale);
    return lv_color_make(r, g, b);
}

lv_color_t contrast_on_fill(lv_color_t fill_col) {
    // Approximate perceived brightness of an LVGL color
    const uint32_t c = lv_color_to32(fill_col);
    const uint32_t r = (c >> 16) & 0xFFU;
    const uint32_t g = (c >> 8) & 0xFFU;
    const uint32_t b = c & 0xFFU;
    return (((r * 299U + g * 587U + b * 114U) / 1000U) >= 155U)
        ? lv_color_hex(0x0F172A)
        : lv_color_hex(0xFFFFFF);
}

void compute_menu_palette(const DeviceConfig &cfg) {
    g_is_light      = is_light_hex(cfg.bg_hex);
    g_accent_hex    = cfg.accent_hex;
    g_value_hex     = cfg.value_hex;
    g_bed_hex       = cfg.bed_hex;
    g_col_bg        = lv_color_hex(cfg.bg_hex);
    g_col_text      = g_is_light ? lv_color_hex(0x0F172A) : lv_color_hex(0xFFFFFF);
    g_col_muted     = g_is_light ? lv_color_hex(0x475569) : lv_color_hex(0x94A3B8);
    g_col_surface   = g_is_light ? lv_color_hex(0xE8EDF4) : lv_color_hex(0x181D29);
    g_col_divider   = g_is_light ? lv_color_hex(0xCBD5E1) : lv_color_hex(0x2E2426);
    g_col_accent    = (g_is_light && is_light_hex(cfg.accent_hex)) ? dim_hex(cfg.accent_hex, 0.55f) : lv_color_hex(cfg.accent_hex);
    g_col_value     = (g_is_light && is_light_hex(cfg.value_hex))  ? dim_hex(cfg.value_hex,  0.52f) : lv_color_hex(cfg.value_hex);
    g_col_bed       = (g_is_light && is_light_hex(cfg.bed_hex))    ? dim_hex(cfg.bed_hex,    0.55f) : lv_color_hex(cfg.bed_hex);
    g_col_accent_dk = g_is_light ? lv_color_hex(0xD5DCE6) : dim_hex(cfg.accent_hex, 0.25f);
    g_col_ok        = g_is_light ? lv_color_hex(0x15803D) : lv_color_hex(0x2ECC71);
    g_col_warn      = g_is_light ? lv_color_hex(0xB45309) : lv_color_hex(0xFF9F1C);
    g_col_err       = g_is_light ? lv_color_hex(0xB91C1C) : lv_color_hex(0xEF4444);
}

lv_color_t role_color(uint8_t role) {
    switch (role) {
        case 0: return g_col_accent;
        case 1: return g_col_bed;
        case 2: return g_col_value;
        case 3: return g_col_muted;
        case 4: return g_col_ok;
        case 5: return g_col_warn;
        case 6: return g_col_err;
        case 7: return lv_color_hex(0xDC2626);
        default: return g_col_muted;
    }
}

void set_hidden(lv_obj_t *obj, bool hidden) {
    if (!obj) return;
    if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

bool is_print_active_state(const TelemetryState &st) {
    return (strcmp(st.print_state, "printing") == 0) || (strcmp(st.print_state, "paused") == 0);
}

bool btn_debounce() {
    const uint32_t now = millis();
    if ((now - g_last_btn_ms) < 220) {
        return false;
    }
    g_last_btn_ms = now;
    return true;
}

void emit_action(const char *act, const char *extra_json = nullptr) {
    if (g_action_cb) {
        g_action_cb(act, extra_json);
    }
}

void notify_cfg_changed(bool reboot_requested) {
    if (g_cfg_ptr) {
        g_cfg_cache = *g_cfg_ptr;
    }
    if (g_cfg_cb) {
        g_cfg_cb(reboot_requested);
    }
}

void format_short_time(uint32_t sec, char *out, size_t out_size) {
    if (sec >= 3600) {
        snprintf(out, out_size, "%luh%02lum", static_cast<unsigned long>(sec / 3600), static_cast<unsigned long>((sec % 3600) / 60));
    } else if (sec >= 60) {
        snprintf(out, out_size, "%lum", static_cast<unsigned long>(sec / 60));
    } else {
        snprintf(out, out_size, "%lus", static_cast<unsigned long>(sec));
    }
}

lv_obj_t *make_sublayer(lv_obj_t *parent) {
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_set_size(obj, 240, 240);
    lv_obj_center(obj);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *make_lbl(lv_obj_t *parent, const lv_font_t *font, lv_color_t col, lv_align_t align, int16_t x, int16_t y, const char *txt) {
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_label_set_text(l, txt);
    lv_obj_align(l, align, x, y);
    return l;
}

lv_obj_t *make_ring_arc(lv_obj_t *parent, int16_t size, int16_t width, uint16_t rot, uint16_t bg_end) {
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, size, size);
    lv_obj_center(a);
    lv_arc_set_rotation(a, rot);
    lv_arc_set_bg_angles(a, 0, bg_end);
    lv_arc_set_range(a, 0, 1000);
    lv_arc_set_value(a, 0);
    lv_obj_remove_style(a, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    return a;
}

// BTT KNOMI V2 circular icon+label medallion button (strictly inside R <= 90px bezel-safe zone)
lv_obj_t *make_medallion(
    lv_obj_t *parent,
    int16_t sz,
    int16_t x,
    int16_t y,
    const char *icon_txt,
    const char *label_txt,
    uint8_t role,
    lv_event_cb_t cb,
    void *user_data = nullptr,
    lv_obj_t **out_icon = nullptr,
    lv_obj_t **out_lbl = nullptr
) {
    const lv_color_t col = role_color(role);
    const bool solid = (role == 7);

    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, sz, sz);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, solid ? col : g_col_surface, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, col, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, solid ? lv_color_hex(0xB91C1C) : col, LV_STATE_PRESSED);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);

    lv_obj_t *ico = lv_label_create(b);
    lv_obj_set_style_text_font(ico, (sz >= 58) ? &lv_font_montserrat_20 : &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(ico, solid ? lv_color_hex(0xFFFFFF) : col, 0);
    lv_label_set_text(ico, icon_txt);
    lv_obj_align(ico, LV_ALIGN_CENTER, 0, (label_txt && label_txt[0]) ? -9 : 0);

    lv_obj_t *lbl = nullptr;
    if (label_txt && label_txt[0]) {
        lbl = lv_label_create(b);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(lbl, solid ? lv_color_hex(0xFFFFFF) : g_col_text, 0);
        lv_label_set_text(lbl, label_txt);
        lv_obj_align(lbl, LV_ALIGN_CENTER, 0, 12);
    }

    if (out_icon) *out_icon = ico;
    if (out_lbl)  *out_lbl  = lbl;
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);

    if (g_med_count < MAX_MEDALLIONS) {
        g_meds[g_med_count++] = {b, ico, lbl, role};
    }
    return b;
}

lv_obj_t *make_pill(
    lv_obj_t *parent,
    int16_t w,
    int16_t h,
    int16_t x,
    int16_t y,
    const char *txt,
    const lv_font_t *font,
    uint8_t role,
    lv_event_cb_t cb,
    void *user_data = nullptr,
    lv_obj_t **out_lbl = nullptr,
    bool register_ref = true
) {
    const lv_color_t col = role_color(role);

    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, g_col_surface, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, col, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, col, LV_STATE_PRESSED);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);

    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, g_col_text, 0);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    if (out_lbl) *out_lbl = l;

    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    if (register_ref && g_pill_count < MAX_PILLS) {
        g_pills[g_pill_count++] = {b, l, role};
    }
    return b;
}

void style_active_pill(lv_obj_t *btn, lv_obj_t *lbl, bool active, lv_color_t active_col, lv_color_t inactive_border) {
    if (!btn) return;
    if (active) {
        lv_obj_set_style_bg_color(btn, active_col, 0);
        lv_obj_set_style_border_color(btn, active_col, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, contrast_on_fill(active_col), 0);
    } else {
        lv_obj_set_style_bg_color(btn, g_col_surface, 0);
        lv_obj_set_style_border_color(btn, inactive_border, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, g_col_text, 0);
    }
}

int16_t heater_max_temp(HeaterSel sel) {
    switch (sel) {
        case HeaterSel::Nozzle:  return 320;
        case HeaterSel::Bed:     return 130;
        case HeaterSel::Chamber: return 80;
    }
    return 320;
}

float heater_current_temp(HeaterSel sel) {
    switch (sel) {
        case HeaterSel::Nozzle:  return g_state_cache.nozzle_temp;
        case HeaterSel::Bed:     return g_state_cache.bed_temp;
        case HeaterSel::Chamber: return g_state_cache.chamber_temp;
    }
    return 0.0f;
}

int16_t heater_live_target(HeaterSel sel) {
    switch (sel) {
        case HeaterSel::Nozzle:  return static_cast<int16_t>(lroundf(g_state_cache.nozzle_target));
        case HeaterSel::Bed:     return static_cast<int16_t>(lroundf(g_state_cache.bed_target));
        case HeaterSel::Chamber: return static_cast<int16_t>(lroundf(g_state_cache.chamber_target));
    }
    return 0;
}

void refresh_print_widgets() {
    const bool paused = (strcmp(g_state_cache.print_state, "paused") == 0);
    if (g_prt_arc) {
        lv_obj_set_style_arc_color(g_prt_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_prt_arc, paused ? g_col_warn : g_col_accent, LV_PART_INDICATOR);
        lv_arc_set_value(g_prt_arc, static_cast<int32_t>(lroundf(g_state_cache.progress * 1000.0f)));
    }
    if (g_prt_title) {
        lv_label_set_text(g_prt_title, paused ? "PAUSED" : "PRINTING");
        lv_obj_set_style_text_color(g_prt_title, paused ? g_col_warn : g_col_value, 0);
    }
    if (g_prt_sub) {
        char buf[32], tbuf[16];
        const int pct = static_cast<int>(lroundf(g_state_cache.progress * 100.0f));
        if (g_state_cache.remaining_sec > 0) {
            format_short_time(g_state_cache.remaining_sec, tbuf, sizeof(tbuf));
            snprintf(buf, sizeof(buf), "%d%%  -%s", pct, tbuf);
        } else if (g_state_cache.elapsed_sec > 0) {
            format_short_time(g_state_cache.elapsed_sec, tbuf, sizeof(tbuf));
            snprintf(buf, sizeof(buf), "%d%%  %s", pct, tbuf);
        } else {
            snprintf(buf, sizeof(buf), "%d%%  N %.0f\xC2\xB0", pct, g_state_cache.nozzle_temp);
        }
        lv_label_set_text(g_prt_sub, buf);
        lv_obj_set_style_text_color(g_prt_sub, g_col_muted, 0);
    }
    if (g_prt_ico_pause) {
        lv_label_set_text(g_prt_ico_pause, paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
        lv_obj_set_style_text_color(g_prt_ico_pause, paused ? g_col_ok : g_col_warn, 0);
    }
    if (g_prt_lbl_pause) {
        lv_label_set_text(g_prt_lbl_pause, paused ? "RESUME" : "PAUSE");
        lv_obj_set_style_text_color(g_prt_lbl_pause, g_col_text, 0);
    }
    if (g_prt_btn_pause) {
        lv_obj_set_style_border_color(g_prt_btn_pause, paused ? g_col_ok : g_col_warn, 0);
        lv_obj_set_style_bg_color(g_prt_btn_pause, g_col_surface, 0);
    }
}

void refresh_temp_widgets() {
    if (!g_temp_target) return;
    const bool has_chm = (g_state_cache.caps & KNOMI_CAP_CHAMBER_HEATER) != 0;
    set_hidden(g_temp_tab_chm, !has_chm);
    if (has_chm) {
        lv_obj_set_size(g_temp_tab_noz, 44, 24);
        lv_obj_set_size(g_temp_tab_bed, 44, 24);
        lv_obj_align(g_temp_tab_noz, LV_ALIGN_CENTER, -46, -62);
        lv_obj_align(g_temp_tab_bed, LV_ALIGN_CENTER,   0, -62);
        lv_obj_align(g_temp_tab_chm, LV_ALIGN_CENTER,  46, -62);
    } else {
        lv_obj_set_size(g_temp_tab_noz, 50, 24);
        lv_obj_set_size(g_temp_tab_bed, 50, 24);
        lv_obj_align(g_temp_tab_noz, LV_ALIGN_CENTER, -30, -62);
        lv_obj_align(g_temp_tab_bed, LV_ALIGN_CENTER,  30, -62);
    }
    if (!has_chm && g_heater == HeaterSel::Chamber) {
        g_heater = HeaterSel::Nozzle;
        g_pending_target = heater_live_target(g_heater);
    }

    style_active_pill(g_temp_tab_noz, g_temp_lbl_noz, g_heater == HeaterSel::Nozzle,  g_col_accent, g_col_accent);
    style_active_pill(g_temp_tab_bed, g_temp_lbl_bed, g_heater == HeaterSel::Bed,     g_col_bed,    g_col_bed);
    style_active_pill(g_temp_tab_chm, g_temp_lbl_chm, g_heater == HeaterSel::Chamber, g_col_value,  g_col_value);

    const lv_color_t hcol = (g_heater == HeaterSel::Bed) ? g_col_bed
        : ((g_heater == HeaterSel::Chamber) ? g_col_value : g_col_accent);
    const int16_t max_t = heater_max_temp(g_heater);
    if (g_temp_arc) {
        const int32_t arc_v = (max_t > 0)
            ? static_cast<int32_t>((static_cast<int32_t>(g_pending_target) * 1000L) / max_t)
            : 0;
        lv_obj_set_style_arc_color(g_temp_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_temp_arc, hcol, LV_PART_INDICATOR);
        lv_arc_set_value(g_temp_arc, arc_v);
    }

    char buf[32];
    snprintf(buf, sizeof(buf), "NOW %.0f\xC2\xB0", heater_current_temp(g_heater));
    lv_label_set_text(g_temp_live, buf);
    lv_obj_set_style_text_color(g_temp_live, g_col_muted, 0);

    if (g_pending_target > 0) {
        snprintf(buf, sizeof(buf), "%d\xC2\xB0", static_cast<int>(g_pending_target));
    } else {
        snprintf(buf, sizeof(buf), "OFF");
    }
    lv_label_set_text(g_temp_target, buf);
    lv_obj_set_style_text_color(g_temp_target, g_col_value, 0);
}

void refresh_ext_widgets() {
    style_active_pill(g_ext_d10, g_ext_lbl_d10, g_ext_dist == 10, g_col_accent, g_col_muted);
    style_active_pill(g_ext_d25, g_ext_lbl_d25, g_ext_dist == 25, g_col_accent, g_col_muted);
    style_active_pill(g_ext_d50, g_ext_lbl_d50, g_ext_dist == 50, g_col_accent, g_col_muted);

    const bool can_ext = (g_state_cache.caps & KNOMI_CAP_CAN_EXTRUDE) != 0;
    const bool ctrl_ok = (g_state_cache.caps & KNOMI_CAP_CONTROL_ENABLED) != 0;
    const bool allow_ext = can_ext && ctrl_ok && !g_stale_cache;
    if (g_ext_btn_ret) {
        if (allow_ext) lv_obj_clear_state(g_ext_btn_ret, LV_STATE_DISABLED);
        else lv_obj_add_state(g_ext_btn_ret, LV_STATE_DISABLED);
    }
    if (g_ext_btn_ext) {
        if (allow_ext) lv_obj_clear_state(g_ext_btn_ext, LV_STATE_DISABLED);
        else lv_obj_add_state(g_ext_btn_ext, LV_STATE_DISABLED);
    }

    if (g_ext_status) {
        char buf[32];
        if (!ctrl_ok) {
            lv_label_set_text(g_ext_status, "READ-ONLY MODE");
            lv_obj_set_style_text_color(g_ext_status, g_col_warn, 0);
        } else if (!can_ext) {
            snprintf(buf, sizeof(buf), "COLD %.0f\xC2\xB0", g_state_cache.nozzle_temp);
            lv_label_set_text(g_ext_status, buf);
            lv_obj_set_style_text_color(g_ext_status, g_col_warn, 0);
        } else {
            snprintf(buf, sizeof(buf), "NOZ %.0f\xC2\xB0 READY", g_state_cache.nozzle_temp);
            lv_label_set_text(g_ext_status, buf);
            lv_obj_set_style_text_color(g_ext_status, g_col_ok, 0);
        }
    }

    const bool has_load   = (g_state_cache.caps & KNOMI_CAP_LOAD_MACRO) != 0;
    const bool has_unload = (g_state_cache.caps & KNOMI_CAP_UNLOAD_MACRO) != 0;
    set_hidden(g_ext_btn_unload, !has_unload);
    set_hidden(g_ext_btn_load,   !has_load);
}

void refresh_move_widgets() {
    const bool has_qgl   = (g_state_cache.caps & KNOMI_CAP_QGL) != 0;
    const bool has_ztilt = (g_state_cache.caps & KNOMI_CAP_ZTILT) != 0;
    const bool has_mesh  = (g_state_cache.caps & KNOMI_CAP_BED_MESH) != 0;

    if (g_move_lbl_level) {
        if (has_qgl) lv_label_set_text(g_move_lbl_level, "QGL");
        else if (has_ztilt) lv_label_set_text(g_move_lbl_level, "Z-TILT");
        else lv_label_set_text(g_move_lbl_level, "LEVEL");
    }
    if (g_move_btn_level) {
        if (has_qgl || has_ztilt) lv_obj_clear_state(g_move_btn_level, LV_STATE_DISABLED);
        else lv_obj_add_state(g_move_btn_level, LV_STATE_DISABLED);
    }
    if (g_move_btn_mesh) {
        if (has_mesh) lv_obj_clear_state(g_move_btn_mesh, LV_STATE_DISABLED);
        else lv_obj_add_state(g_move_btn_mesh, LV_STATE_DISABLED);
    }
}

void refresh_settings_widgets() {
    const DeviceConfig &c = g_cfg_ptr ? *g_cfg_ptr : g_cfg_cache;
    char buf[28];
    if (g_set_bl_val) {
        snprintf(buf, sizeof(buf), "BL %u/16", static_cast<unsigned>(c.brightness));
        lv_label_set_text(g_set_bl_val, buf);
        lv_obj_set_style_text_color(g_set_bl_val, g_col_text, 0);
    }
    if (g_set_lbl_rot) {
        snprintf(buf, sizeof(buf), "ROT %u\xC2\xB0", static_cast<unsigned>((c.rotation & 3U) * 90U));
        lv_label_set_text(g_set_lbl_rot, buf);
    }
    if (g_set_lbl_gif) {
        lv_label_set_text(g_set_lbl_gif, c.use_gifs ? "GIF ON" : "GIF OFF");
    }
    if (g_set_lbl_sleep) {
        if (c.sleep_min == 0) snprintf(buf, sizeof(buf), "SLEEP: OFF");
        else snprintf(buf, sizeof(buf), "SLEEP: %um", static_cast<unsigned>(c.sleep_min));
        lv_label_set_text(g_set_lbl_sleep, buf);
    }
}

void refresh_info_widgets(bool refresh_fs) {
    char buf[40];
    if (g_info_fw) {
        snprintf(buf, sizeof(buf), "FW v%s", KNOMI_FW_VERSION);
        lv_label_set_text(g_info_fw, buf);
        lv_obj_set_style_text_color(g_info_fw, g_col_value, 0);
    }
    if (g_info_klip) {
        snprintf(buf, sizeof(buf), "KLIPPER: %s", g_state_cache.klipper_state[0] ? g_state_cache.klipper_state : "offline");
        lv_label_set_text(g_info_klip, buf);
        lv_obj_set_style_text_color(g_info_klip, g_col_text, 0);
    }
    if (g_info_host) {
        lv_label_set_text(g_info_host, g_state_cache.host_url[0] ? g_state_cache.host_url : "USB 115200");
        lv_obj_set_style_text_color(g_info_host, g_col_bed, 0);
    }
    if (g_info_link) {
        snprintf(buf, sizeof(buf), "OK:%lu   BAD:%lu",
                 static_cast<unsigned long>(g_state_cache.ok_frames),
                 static_cast<unsigned long>(g_state_cache.bad_frames));
        lv_label_set_text(g_info_link, buf);
        lv_obj_set_style_text_color(g_info_link, g_col_muted, 0);
    }
    if (g_info_fs && refresh_fs) {
        uint32_t used_kb = 0, total_kb = 0;
        uint16_t count = 0;
        gif_manager_storage_stats(used_kb, total_kb, count);
        snprintf(buf, sizeof(buf), "FS: %lu/%lu KB (%u GIF)",
                 static_cast<unsigned long>(used_kb),
                 static_cast<unsigned long>(total_kb),
                 static_cast<unsigned>(count));
        lv_label_set_text(g_info_fs, buf);
        lv_obj_set_style_text_color(g_info_fs, g_col_muted, 0);
    }
}

void show_screen(MenuScreen s) {
    g_screen = s;
    const bool open = (s != MenuScreen::Closed);
    set_hidden(g_root, !open);
    if (!open) return;

    lv_obj_move_foreground(g_root);
    // Outer decorative bezel ring shows on screens without their own live arc
    const bool has_own_arc = (s == MenuScreen::Print || s == MenuScreen::Temp);
    set_hidden(g_ring, has_own_arc);

    set_hidden(g_hub_layer,    s != MenuScreen::Hub);
    set_hidden(g_prt_layer,    s != MenuScreen::Print);
    set_hidden(g_cancel_layer, s != MenuScreen::ConfirmCancel);
    set_hidden(g_temp_layer,   s != MenuScreen::Temp);
    set_hidden(g_move_layer,   s != MenuScreen::Move);
    set_hidden(g_ext_layer,    s != MenuScreen::Extrude);
    set_hidden(g_sys_layer,    s != MenuScreen::System);
    set_hidden(g_reboot_layer, s != MenuScreen::ConfirmReboot);
    set_hidden(g_set_layer,    s != MenuScreen::Settings);
    set_hidden(g_info_layer,   s != MenuScreen::Info);

    if (s == MenuScreen::Print) {
        refresh_print_widgets();
    } else if (s == MenuScreen::Temp) {
        g_pending_target = heater_live_target(g_heater);
        if (g_pending_target == 0) {
            if (g_heater == HeaterSel::Nozzle) g_pending_target = static_cast<int16_t>(g_cfg_cache.pla_noz);
            else if (g_heater == HeaterSel::Bed) g_pending_target = static_cast<int16_t>(g_cfg_cache.pla_bed);
            else g_pending_target = 45;
        }
        refresh_temp_widgets();
    } else if (s == MenuScreen::Move) {
        refresh_move_widgets();
    } else if (s == MenuScreen::Extrude) {
        refresh_ext_widgets();
    } else if (s == MenuScreen::Settings) {
        refresh_settings_widgets();
    } else if (s == MenuScreen::Info) {
        refresh_info_widgets(true);
    }
}

// --- Event Callbacks ---

void on_close_click(lv_event_t *) {
    if (!btn_debounce()) return;
    show_screen(MenuScreen::Closed);
}

void on_back_hub_click(lv_event_t *) {
    if (!btn_debounce()) return;
    if (g_screen == MenuScreen::Temp && g_temp_return_print) {
        g_temp_return_print = false;
        show_screen(MenuScreen::Print);
        return;
    }
    show_screen(MenuScreen::Hub);
}

void on_back_sys_click(lv_event_t *) {
    if (!btn_debounce()) return;
    show_screen(MenuScreen::System);
}

void on_open_screen(lv_event_t *e) {
    if (!btn_debounce()) return;
    g_temp_return_print = false;
    const uintptr_t target = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
    show_screen(static_cast<MenuScreen>(target));
}

void on_print_open_temp(lv_event_t *) {
    if (!btn_debounce()) return;
    g_temp_return_print = true;
    show_screen(MenuScreen::Temp);
}

void on_print_pause_toggle(lv_event_t *) {
    if (!btn_debounce()) return;
    const bool paused = (strcmp(g_state_cache.print_state, "paused") == 0);
    emit_action(paused ? "resume" : "pause");
}

void on_print_ask_cancel(lv_event_t *) {
    if (!btn_debounce()) return;
    show_screen(MenuScreen::ConfirmCancel);
}

void on_cancel_keep(lv_event_t *) {
    if (!btn_debounce()) return;
    show_screen(MenuScreen::Print);
}

void on_cancel_confirmed(lv_event_t *) {
    if (!btn_debounce()) return;
    emit_action("cancel");
    show_screen(MenuScreen::Closed);
}

void on_simple_action(lv_event_t *e) {
    if (!btn_debounce()) return;
    const char *act = static_cast<const char *>(lv_event_get_user_data(e));
    if (act) emit_action(act);
}

void on_heater_select(lv_event_t *e) {
    if (!btn_debounce()) return;
    g_heater = static_cast<HeaterSel>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    g_pending_target = heater_live_target(g_heater);
    refresh_temp_widgets();
}

void on_temp_dial(lv_event_t *e) {
    const lv_event_code_t code = lv_event_get_code(e);
    const intptr_t sign = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
    int32_t step = 0;
    if (code == LV_EVENT_CLICKED) {
        if (!btn_debounce()) return;
        step = sign * 5;
    } else if (code == LV_EVENT_LONG_PRESSED_REPEAT) {
        const uint32_t now = millis();
        if ((now - g_last_repeat_ms) < 120) return;
        g_last_repeat_ms = now;
        step = sign * 10;
    } else {
        return;
    }
    int32_t next = static_cast<int32_t>(g_pending_target) + step;
    const int32_t hi = heater_max_temp(g_heater);
    if (next < 0) next = 0;
    if (next > hi) next = hi;
    g_pending_target = static_cast<int16_t>(next);
    refresh_temp_widgets();
}

void on_temp_apply(lv_event_t *) {
    if (!btn_debounce()) return;
    const char *hname = "extruder";
    if (g_heater == HeaterSel::Bed) hname = "heater_bed";
    else if (g_heater == HeaterSel::Chamber) hname = "chamber";
    char extra[64];
    snprintf(extra, sizeof(extra), "\"heater\":\"%s\",\"target\":%d", hname, static_cast<int>(g_pending_target));
    emit_action("set_temp", extra);
}

void on_preset_click(lv_event_t *e) {
    if (!btn_debounce()) return;
    const uintptr_t idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
    if (idx == 3) {
        g_pending_target = 0;
        refresh_temp_widgets();
        const char *hname = "extruder";
        if (g_heater == HeaterSel::Bed) hname = "heater_bed";
        else if (g_heater == HeaterSel::Chamber) hname = "chamber";
        char extra[64];
        snprintf(extra, sizeof(extra), "\"heater\":\"%s\",\"target\":0", hname);
        emit_action("set_temp", extra);
        return;
    }
    uint16_t noz = g_cfg_cache.pla_noz;
    uint16_t bed = g_cfg_cache.pla_bed;
    if (idx == 1) { noz = g_cfg_cache.petg_noz; bed = g_cfg_cache.petg_bed; }
    else if (idx == 2) { noz = g_cfg_cache.abs_noz; bed = g_cfg_cache.abs_bed; }

    g_pending_target = (g_heater == HeaterSel::Bed) ? static_cast<int16_t>(bed) : static_cast<int16_t>(noz);
    refresh_temp_widgets();

    char extra[64];
    snprintf(extra, sizeof(extra), "\"nozzle\":%u,\"bed\":%u", static_cast<unsigned>(noz), static_cast<unsigned>(bed));
    emit_action("preheat", extra);
}

void on_ext_dist(lv_event_t *e) {
    if (!btn_debounce()) return;
    g_ext_dist = static_cast<int16_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    refresh_ext_widgets();
}

void on_ext_move(lv_event_t *e) {
    if (!btn_debounce()) return;
    const intptr_t sign = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
    const int dist = static_cast<int>(sign * g_ext_dist);
    char extra[64];
    snprintf(extra, sizeof(extra), "\"dist\":%d,\"speed\":300", dist);
    emit_action("extrude", extra);
}

void on_set_bl(lv_event_t *e) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    const intptr_t delta = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
    int v = static_cast<int>(g_cfg_ptr->brightness) + static_cast<int>(delta);
    if (v < 1) v = 1;
    if (v > 16) v = 16;
    g_cfg_ptr->brightness = static_cast<uint8_t>(v);
    notify_cfg_changed(false);
    refresh_settings_widgets();
}

void on_set_rot(lv_event_t *) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    g_cfg_ptr->rotation = static_cast<uint8_t>((g_cfg_ptr->rotation + 1U) % 4U);
    notify_cfg_changed(false);
    refresh_settings_widgets();
}

void on_set_gif(lv_event_t *) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    g_cfg_ptr->use_gifs = !g_cfg_ptr->use_gifs;
    notify_cfg_changed(false);
    refresh_settings_widgets();
}

void on_set_sleep(lv_event_t *) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    const uint8_t cur = g_cfg_ptr->sleep_min;
    if (cur == 0) g_cfg_ptr->sleep_min = 5;
    else if (cur <= 5) g_cfg_ptr->sleep_min = 10;
    else if (cur <= 10) g_cfg_ptr->sleep_min = 30;
    else g_cfg_ptr->sleep_min = 0;
    notify_cfg_changed(false);
    refresh_settings_widgets();
}

void on_reboot_confirmed(lv_event_t *) {
    if (!btn_debounce()) return;
    show_screen(MenuScreen::Closed);
    notify_cfg_changed(true);
}

// --- Screen Builders (all targets strictly inside R <= 90px bezel-safe zone) ---

void build_hub() {
    g_hub_layer = make_sublayer(g_root);
    g_hub_title = make_lbl(g_hub_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "CONTROL");

    make_medallion(g_hub_layer, 56, -44, -28, LV_SYMBOL_CHARGE,   "TEMP", 0, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Temp)));
    make_medallion(g_hub_layer, 56,  44, -28, LV_SYMBOL_HOME,     "MOVE", 1, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Move)));
    make_medallion(g_hub_layer, 56, -44,  28, LV_SYMBOL_DOWN,     "EXT",  2, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Extrude)));
    make_medallion(g_hub_layer, 56,  44,  28, LV_SYMBOL_SETTINGS, "SYS",  3, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::System)));

    make_pill(g_hub_layer, 68, 26, 0, 74, LV_SYMBOL_CLOSE " CLOSE", &lv_font_montserrat_12, 3, on_close_click);
}

void build_print() {
    g_prt_layer = make_sublayer(g_root);
    g_prt_arc   = make_ring_arc(g_prt_layer, 206, 6, 270, 360);
    g_prt_title = make_lbl(g_prt_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -78, "PRINTING");
    g_prt_sub   = make_lbl(g_prt_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -60, "0%");

    g_prt_btn_pause = make_medallion(g_prt_layer, 56, -44, -20, LV_SYMBOL_PAUSE,  "PAUSE",  5, on_print_pause_toggle, nullptr, &g_prt_ico_pause, &g_prt_lbl_pause);
    make_medallion(g_prt_layer,                   56,  44, -20, LV_SYMBOL_CHARGE, "TEMP",   0, on_print_open_temp);
    make_medallion(g_prt_layer,                   56, -44,  32, LV_SYMBOL_CLOSE,  "CANCEL", 6, on_print_ask_cancel);
    make_medallion(g_prt_layer,                   56,  44,  32, LV_SYMBOL_LIST,   "MORE",   3, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Hub)));

    make_pill(g_prt_layer, 66, 24, 0, 76, "CLOSE", &lv_font_montserrat_12, 3, on_close_click);
}

void build_cancel_confirm() {
    g_cancel_layer = make_sublayer(g_root);
    g_cancel_title = make_lbl(g_cancel_layer, &lv_font_montserrat_16, g_col_err,   LV_ALIGN_CENTER, 0, -52, LV_SYMBOL_WARNING " CANCEL?");
    g_cancel_sub   = make_lbl(g_cancel_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -28, "Stop active print");

    make_medallion(g_cancel_layer, 62, -44, 18, LV_SYMBOL_LEFT,  "KEEP", 4, on_cancel_keep);
    make_medallion(g_cancel_layer, 62,  44, 18, LV_SYMBOL_CLOSE, "STOP", 7, on_cancel_confirmed);
}

void build_temp() {
    g_temp_layer = make_sublayer(g_root);
    g_temp_arc   = make_ring_arc(g_temp_layer, 206, 8, 135, 270);

    g_temp_tab_noz = make_pill(g_temp_layer, 44, 24, -46, -62, "NOZ", &lv_font_montserrat_12, 0, on_heater_select, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Nozzle)),  &g_temp_lbl_noz, false);
    g_temp_tab_bed = make_pill(g_temp_layer, 44, 24,   0, -62, "BED", &lv_font_montserrat_12, 1, on_heater_select, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Bed)),     &g_temp_lbl_bed, false);
    g_temp_tab_chm = make_pill(g_temp_layer, 44, 24,  46, -62, "CHM", &lv_font_montserrat_12, 2, on_heater_select, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Chamber)), &g_temp_lbl_chm, false);

    g_temp_live   = make_lbl(g_temp_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -34, "NOW --");
    g_temp_target = make_lbl(g_temp_layer, &lv_font_montserrat_28, g_col_value, LV_ALIGN_CENTER, 0,  -6, "OFF");

    lv_obj_t *b_minus = make_medallion(g_temp_layer, 44, -62, -6, LV_SYMBOL_MINUS, "", 3, nullptr, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    lv_obj_add_event_cb(b_minus, on_temp_dial, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    lv_obj_add_event_cb(b_minus, on_temp_dial, LV_EVENT_LONG_PRESSED_REPEAT, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));

    lv_obj_t *b_plus = make_medallion(g_temp_layer, 44, 62, -6, LV_SYMBOL_PLUS, "", 0, nullptr, reinterpret_cast<void *>(static_cast<intptr_t>(1)));
    lv_obj_add_event_cb(b_plus, on_temp_dial, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(1)));
    lv_obj_add_event_cb(b_plus, on_temp_dial, LV_EVENT_LONG_PRESSED_REPEAT, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    make_pill(g_temp_layer, 44, 26, -48, 34, "PLA",  &lv_font_montserrat_12, 2, on_preset_click, reinterpret_cast<void *>(static_cast<uintptr_t>(0)));
    make_pill(g_temp_layer, 44, 26,   0, 34, "PETG", &lv_font_montserrat_12, 1, on_preset_click, reinterpret_cast<void *>(static_cast<uintptr_t>(1)));
    make_pill(g_temp_layer, 44, 26,  48, 34, "ABS",  &lv_font_montserrat_12, 0, on_preset_click, reinterpret_cast<void *>(static_cast<uintptr_t>(2)));

    make_pill(g_temp_layer, 42, 26, -44, 68, LV_SYMBOL_LEFT, &lv_font_montserrat_14, 3, on_back_hub_click);
    make_pill(g_temp_layer, 42, 26,   0, 68, "OFF",          &lv_font_montserrat_12, 5, on_preset_click, reinterpret_cast<void *>(static_cast<uintptr_t>(3)));
    make_pill(g_temp_layer, 42, 26,  44, 68, LV_SYMBOL_OK,   &lv_font_montserrat_14, 4, on_temp_apply);
}

void build_move() {
    g_move_layer = make_sublayer(g_root);
    g_move_title = make_lbl(g_move_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "MOVE & LEVEL");

    make_medallion(g_move_layer,                    56, -44, -28, LV_SYMBOL_HOME,    "HOME",   0, on_simple_action, const_cast<char *>("home"));
    g_move_btn_level = make_medallion(g_move_layer, 56,  44, -28, LV_SYMBOL_REFRESH, "Z-TILT", 1, on_simple_action, const_cast<char *>("level"), nullptr, &g_move_lbl_level);
    g_move_btn_mesh  = make_medallion(g_move_layer, 56, -44,  28, LV_SYMBOL_LIST,    "MESH",   2, on_simple_action, const_cast<char *>("bed_mesh"));
    make_medallion(g_move_layer,                    56,  44,  28, LV_SYMBOL_POWER,   "OFF",    3, on_simple_action, const_cast<char *>("motors_off"));

    make_pill(g_move_layer, 68, 26, 0, 74, "BACK", &lv_font_montserrat_12, 3, on_back_hub_click);
}

void build_extrude() {
    g_ext_layer  = make_sublayer(g_root);
    g_ext_title  = make_lbl(g_ext_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -78, "EXTRUDE");
    g_ext_status = make_lbl(g_ext_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -60, "NOZ --");

    g_ext_d10 = make_pill(g_ext_layer, 44, 24, -48, -38, "10mm", &lv_font_montserrat_12, 3, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(10)), &g_ext_lbl_d10, false);
    g_ext_d25 = make_pill(g_ext_layer, 44, 24,   0, -38, "25mm", &lv_font_montserrat_12, 3, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(25)), &g_ext_lbl_d25, false);
    g_ext_d50 = make_pill(g_ext_layer, 44, 24,  48, -38, "50mm", &lv_font_montserrat_12, 3, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(50)), &g_ext_lbl_d50, false);

    g_ext_btn_ret = make_medallion(g_ext_layer, 58, -44, 4, LV_SYMBOL_UP,   "RET", 1, on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    g_ext_btn_ext = make_medallion(g_ext_layer, 58,  44, 4, LV_SYMBOL_DOWN, "EXT", 0, on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    g_ext_btn_unload = make_pill(g_ext_layer, 58, 24, -34, 46, "UNLOAD", &lv_font_montserrat_12, 5, on_simple_action, const_cast<char *>("unload_filament"));
    g_ext_btn_load   = make_pill(g_ext_layer, 58, 24,  34, 46, "LOAD",   &lv_font_montserrat_12, 4, on_simple_action, const_cast<char *>("load_filament"));

    make_pill(g_ext_layer, 66, 24, 0, 76, "BACK", &lv_font_montserrat_12, 3, on_back_hub_click);
}

void build_system() {
    g_sys_layer = make_sublayer(g_root);
    g_sys_title = make_lbl(g_sys_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "SYSTEM");

    make_medallion(g_sys_layer, 56, -44, -28, LV_SYMBOL_POWER,    "COOL",   4, on_simple_action, const_cast<char *>("cooldown"));
    make_medallion(g_sys_layer, 56,  44, -28, LV_SYMBOL_SETTINGS, "SETUP",  1, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Settings)));
    make_medallion(g_sys_layer, 56, -44,  28, LV_SYMBOL_EYE_OPEN, "INFO",   2, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Info)));
    make_medallion(g_sys_layer, 56,  44,  28, LV_SYMBOL_REFRESH,  "REBOOT", 5, on_open_screen, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::ConfirmReboot)));

    make_pill(g_sys_layer, 68, 26, 0, 74, "BACK", &lv_font_montserrat_12, 3, on_back_hub_click);
}

void build_reboot_confirm() {
    g_reboot_layer = make_sublayer(g_root);
    g_reboot_title = make_lbl(g_reboot_layer, &lv_font_montserrat_16, g_col_warn,  LV_ALIGN_CENTER, 0, -48, "REBOOT DISPLAY?");
    g_reboot_sub   = make_lbl(g_reboot_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -24, "Print is unaffected");

    make_medallion(g_reboot_layer, 62, -44, 18, LV_SYMBOL_LEFT,    "NO",  3, on_back_sys_click);
    make_medallion(g_reboot_layer, 62,  44, 18, LV_SYMBOL_REFRESH, "YES", 5, on_reboot_confirmed);
}

void build_settings() {
    g_set_layer = make_sublayer(g_root);
    g_set_title = make_lbl(g_set_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "SETTINGS");

    make_pill(g_set_layer, 36, 30, -56, -40, LV_SYMBOL_MINUS, &lv_font_montserrat_14, 3, on_set_bl, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    g_set_bl_val = make_lbl(g_set_layer, &lv_font_montserrat_14, g_col_text, LV_ALIGN_CENTER, 0, -40, "BL 16/16");
    make_pill(g_set_layer, 36, 30,  56, -40, LV_SYMBOL_PLUS,  &lv_font_montserrat_14, 0, on_set_bl, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    make_pill(g_set_layer, 72, 32, -40, -2, "ROT 0\xC2\xB0", &lv_font_montserrat_12, 1, on_set_rot, nullptr, &g_set_lbl_rot);
    make_pill(g_set_layer, 72, 32,  40, -2, "GIF ON",        &lv_font_montserrat_12, 2, on_set_gif, nullptr, &g_set_lbl_gif);

    make_pill(g_set_layer, 118, 28, 0, 34, "SLEEP: OFF", &lv_font_montserrat_12, 3, on_set_sleep, nullptr, &g_set_lbl_sleep);
    make_pill(g_set_layer,  68, 26, 0, 72, "BACK",       &lv_font_montserrat_12, 3, on_back_sys_click);
}

void build_info() {
    g_info_layer = make_sublayer(g_root);
    g_info_title = make_lbl(g_info_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "DEVICE INFO");
    g_info_fw    = make_lbl(g_info_layer, &lv_font_montserrat_12, g_col_value, LV_ALIGN_CENTER, 0, -48, "FW v" KNOMI_FW_VERSION);
    g_info_klip  = make_lbl(g_info_layer, &lv_font_montserrat_12, g_col_text,  LV_ALIGN_CENTER, 0, -28, "KLIPPER: --");
    g_info_host  = make_lbl(g_info_layer, &lv_font_montserrat_12, g_col_bed,   LV_ALIGN_CENTER, 0,  -8, "USB 115200");
    g_info_link  = make_lbl(g_info_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0,  12, "OK:0   BAD:0");
    g_info_fs    = make_lbl(g_info_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0,  32, "FS: --");

    make_pill(g_info_layer, 68, 26, 0, 72, "BACK", &lv_font_montserrat_12, 3, on_back_sys_click);
}

void retheme_all_widgets() {
    if (g_root) lv_obj_set_style_bg_color(g_root, g_col_bg, 0);
    if (g_ring) {
        lv_obj_set_style_arc_color(g_ring, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_ring, g_col_accent, LV_PART_INDICATOR);
    }

    for (size_t i = 0; i < g_med_count; ++i) {
        const MedallionRef &m = g_meds[i];
        const lv_color_t col = role_color(m.role);
        const bool solid = (m.role == 7);
        lv_obj_set_style_bg_color(m.btn, solid ? col : g_col_surface, 0);
        lv_obj_set_style_border_color(m.btn, col, 0);
        lv_obj_set_style_bg_color(m.btn, solid ? lv_color_hex(0xB91C1C) : col, LV_STATE_PRESSED);
        if (m.icon) lv_obj_set_style_text_color(m.icon, solid ? lv_color_hex(0xFFFFFF) : col, 0);
        if (m.lbl)  lv_obj_set_style_text_color(m.lbl,  solid ? lv_color_hex(0xFFFFFF) : g_col_text, 0);
    }
    for (size_t i = 0; i < g_pill_count; ++i) {
        const PillRef &p = g_pills[i];
        const lv_color_t col = role_color(p.role);
        lv_obj_set_style_bg_color(p.btn, g_col_surface, 0);
        lv_obj_set_style_border_color(p.btn, col, 0);
        lv_obj_set_style_bg_color(p.btn, col, LV_STATE_PRESSED);
        if (p.lbl) lv_obj_set_style_text_color(p.lbl, g_col_text, 0);
    }

    if (g_hub_title)    lv_obj_set_style_text_color(g_hub_title, g_col_value, 0);
    if (g_move_title)   lv_obj_set_style_text_color(g_move_title, g_col_value, 0);
    if (g_ext_title)    lv_obj_set_style_text_color(g_ext_title, g_col_value, 0);
    if (g_sys_title)    lv_obj_set_style_text_color(g_sys_title, g_col_value, 0);
    if (g_set_title)    lv_obj_set_style_text_color(g_set_title, g_col_value, 0);
    if (g_info_title)   lv_obj_set_style_text_color(g_info_title, g_col_value, 0);
    if (g_cancel_title) lv_obj_set_style_text_color(g_cancel_title, g_col_err, 0);
    if (g_cancel_sub)   lv_obj_set_style_text_color(g_cancel_sub, g_col_muted, 0);
    if (g_reboot_title) lv_obj_set_style_text_color(g_reboot_title, g_col_warn, 0);
    if (g_reboot_sub)   lv_obj_set_style_text_color(g_reboot_sub, g_col_muted, 0);

    refresh_print_widgets();
    refresh_temp_widgets();
    refresh_ext_widgets();
    refresh_settings_widgets();
    refresh_info_widgets(false);
}

}  // namespace

void ui_menu_init(lv_obj_t *scr, DeviceConfig *cfg) {
    g_cfg_ptr = cfg;
    if (cfg) g_cfg_cache = *cfg;
    compute_menu_palette(g_cfg_cache);
    g_med_count = 0;
    g_pill_count = 0;

    g_root = lv_obj_create(scr);
    lv_obj_set_size(g_root, 240, 240);
    lv_obj_center(g_root);
    lv_obj_set_style_bg_color(g_root, g_col_bg, 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_root, 0, 0);
    lv_obj_set_style_pad_all(g_root, 0, 0);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

    g_ring = make_ring_arc(g_root, 206, 3, 270, 360);
    lv_arc_set_value(g_ring, 1000);
    lv_obj_set_style_arc_color(g_ring, g_col_accent_dk, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_ring, g_col_accent_dk, LV_PART_INDICATOR);

    build_hub();
    build_print();
    build_cancel_confirm();
    build_temp();
    build_move();
    build_extrude();
    build_system();
    build_reboot_confirm();
    build_settings();
    build_info();

    retheme_all_widgets();
    show_screen(MenuScreen::Closed);
}

void ui_menu_set_action_callback(UiActionCallback cb) {
    g_action_cb = cb;
}

void ui_menu_set_config_callback(UiConfigChangedCallback cb) {
    g_cfg_cb = cb;
}

void ui_menu_apply_config(const DeviceConfig &cfg) {
    g_cfg_cache = cfg;
    compute_menu_palette(cfg);
    retheme_all_widgets();
}

bool ui_menu_is_open() {
    return g_screen != MenuScreen::Closed;
}

void ui_menu_open_hub(const TelemetryState &state, const DeviceConfig &cfg) {
    g_state_cache = state;
    g_cfg_cache = cfg;
    g_temp_return_print = false;
    show_screen(is_print_active_state(state) ? MenuScreen::Print : MenuScreen::Hub);
}

void ui_menu_close() {
    show_screen(MenuScreen::Closed);
}

bool ui_menu_handle_back() {
    if (g_screen == MenuScreen::Closed) return false;
    if (g_screen == MenuScreen::ConfirmCancel) {
        show_screen(MenuScreen::Print);
    } else if (g_screen == MenuScreen::ConfirmReboot || g_screen == MenuScreen::Settings || g_screen == MenuScreen::Info) {
        show_screen(MenuScreen::System);
    } else if (g_screen == MenuScreen::Temp && g_temp_return_print) {
        g_temp_return_print = false;
        show_screen(MenuScreen::Print);
    } else if (g_screen == MenuScreen::Hub || g_screen == MenuScreen::Print) {
        show_screen(MenuScreen::Closed);
    } else {
        show_screen(MenuScreen::Hub);
    }
    return true;
}

void ui_menu_update(const TelemetryState &state, const DeviceConfig &cfg, bool is_stale) {
    g_state_cache = state;
    g_cfg_cache = cfg;
    g_stale_cache = is_stale;

    if (g_screen == MenuScreen::Closed) return;

    if (g_screen == MenuScreen::Hub && g_hub_title) {
        const bool ctrl_ok = (state.caps & KNOMI_CAP_CONTROL_ENABLED) != 0;
        lv_label_set_text(g_hub_title, is_stale ? "NO LINK" : (ctrl_ok ? "CONTROL" : "READ-ONLY"));
        lv_obj_set_style_text_color(g_hub_title, (is_stale || !ctrl_ok) ? g_col_warn : g_col_value, 0);
    } else if (g_screen == MenuScreen::Print) {
        refresh_print_widgets();
    } else if (g_screen == MenuScreen::Temp) {
        refresh_temp_widgets();
    } else if (g_screen == MenuScreen::Move) {
        refresh_move_widgets();
    } else if (g_screen == MenuScreen::Extrude) {
        refresh_ext_widgets();
    } else if (g_screen == MenuScreen::Info) {
        refresh_info_widgets(false);
    }
}
