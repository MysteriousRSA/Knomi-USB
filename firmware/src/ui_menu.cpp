#include "ui_menu.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gif_manager.h"

namespace {

enum class Overlay : uint8_t {
    None = 0,
    PrintControl,
    ConfirmCancel,
    TempDial,
    ConfirmReboot,
    Info,
};

enum class HeaterSel : uint8_t {
    Nozzle = 0,
    Bed,
    Chamber,
};

// Adaptive light/dark palette tokens (synced with ui.cpp)
bool       g_is_light      = false;
lv_color_t g_col_bg        = LV_COLOR_MAKE(0x00, 0x00, 0x00);
lv_color_t g_col_text      = LV_COLOR_MAKE(0xFF, 0xFF, 0xFF);
lv_color_t g_col_muted     = LV_COLOR_MAKE(0x94, 0xA3, 0xB8);
lv_color_t g_col_surface   = LV_COLOR_MAKE(0x18, 0x1D, 0x29);
lv_color_t g_col_accent    = LV_COLOR_MAKE(0xC0, 0x2F, 0x30);
lv_color_t g_col_accent_dk = LV_COLOR_MAKE(0x30, 0x0C, 0x0C);
lv_color_t g_col_value     = LV_COLOR_MAKE(0xFF, 0xD1, 0x64);
lv_color_t g_col_bed       = LV_COLOR_MAKE(0x38, 0xBD, 0xF8);
lv_color_t g_col_ok        = LV_COLOR_MAKE(0x2E, 0xCC, 0x71);
lv_color_t g_col_warn      = LV_COLOR_MAKE(0xFF, 0x9F, 0x1C);
lv_color_t g_col_err       = LV_COLOR_MAKE(0xEF, 0x44, 0x44);

uint8_t g_active_page = 0;
Overlay g_overlay = Overlay::None;
bool    g_temp_return_print = false;
UiActionCallback g_action_cb = nullptr;
UiConfigChangedCallback g_cfg_cb = nullptr;
DeviceConfig *g_cfg_ptr = nullptr;
DeviceConfig g_cfg_cache;
TelemetryState g_state_cache;
bool g_stale_cache = true;
uint32_t g_last_btn_ms = 0;
uint32_t g_last_repeat_ms = 0;

// Separate layers: transparent carousel pages (dots stay visible) + opaque modal overlays (cover dots)
lv_obj_t *g_pages_root = nullptr;
lv_obj_t *g_pages_ring = nullptr;
lv_obj_t *g_ov_root    = nullptr;
lv_obj_t *g_ov_ring    = nullptr;

struct MedallionRef {
    lv_obj_t *btn;
    lv_obj_t *icon;
    lv_obj_t *lbl;
    uint8_t   role;   // 0=accent, 1=bed, 2=value, 3=muted, 4=ok, 5=warn, 6=err
    bool      solid;  // bold filled BTT medallion
};

struct PillRef {
    lv_obj_t *btn;
    lv_obj_t *lbl;
    uint8_t   role;
};

constexpr size_t MAX_MEDALLIONS = 28;
constexpr size_t MAX_PILLS      = 24;
MedallionRef g_meds[MAX_MEDALLIONS];
size_t       g_med_count = 0;
PillRef      g_pills[MAX_PILLS];
size_t       g_pill_count = 0;

// --- Carousel Page 1: Interactive Temps ---
lv_obj_t *g_p1_layer   = nullptr;
lv_obj_t *g_p1_title   = nullptr;
lv_obj_t *g_p1_noz_btn = nullptr;
lv_obj_t *g_p1_noz_val = nullptr;
lv_obj_t *g_p1_noz_tgt = nullptr;
lv_obj_t *g_p1_bed_btn = nullptr;
lv_obj_t *g_p1_bed_val = nullptr;
lv_obj_t *g_p1_bed_tgt = nullptr;
lv_obj_t *g_p1_chm_btn = nullptr;
lv_obj_t *g_p1_chm_lbl = nullptr;
lv_obj_t *g_p1_cool    = nullptr;

// --- Carousel Page 2: Interactive Extrude ---
lv_obj_t *g_p2_layer   = nullptr;
lv_obj_t *g_p2_title   = nullptr;
lv_obj_t *g_p2_status  = nullptr;
lv_obj_t *g_ext_d10    = nullptr;
lv_obj_t *g_ext_l10    = nullptr;
lv_obj_t *g_ext_d25    = nullptr;
lv_obj_t *g_ext_l25    = nullptr;
lv_obj_t *g_ext_d50    = nullptr;
lv_obj_t *g_ext_l50    = nullptr;
lv_obj_t *g_ext_ret    = nullptr;
lv_obj_t *g_ext_ext    = nullptr;
lv_obj_t *g_ext_unload = nullptr;
lv_obj_t *g_ext_load   = nullptr;
int16_t   g_ext_dist   = 25;

// --- Carousel Page 3: Interactive Move & Level ---
lv_obj_t *g_p3_layer     = nullptr;
lv_obj_t *g_p3_title     = nullptr;
lv_obj_t *g_move_level   = nullptr;
lv_obj_t *g_move_lbl_lvl = nullptr;
lv_obj_t *g_move_mesh    = nullptr;

// --- Carousel Page 4: Interactive Settings ---
lv_obj_t *g_p4_layer     = nullptr;
lv_obj_t *g_p4_title     = nullptr;
lv_obj_t *g_set_bl_val   = nullptr;
lv_obj_t *g_set_lbl_rot  = nullptr;
lv_obj_t *g_set_lbl_gif  = nullptr;
lv_obj_t *g_set_lbl_slp  = nullptr;

// --- Overlay: Print Control ---
lv_obj_t *g_ov_prt_layer     = nullptr;
lv_obj_t *g_ov_prt_arc       = nullptr;
lv_obj_t *g_ov_prt_title     = nullptr;
lv_obj_t *g_ov_prt_sub       = nullptr;
lv_obj_t *g_ov_prt_btn_pause = nullptr;
lv_obj_t *g_ov_prt_ico_pause = nullptr;
lv_obj_t *g_ov_prt_lbl_pause = nullptr;

// --- Overlay: Confirm Cancel ---
lv_obj_t *g_ov_cancel_layer = nullptr;
lv_obj_t *g_ov_cancel_title = nullptr;
lv_obj_t *g_ov_cancel_sub   = nullptr;

// --- Overlay: Temp Dial (BTT 270 deg circular dial) ---
lv_obj_t *g_ov_temp_layer = nullptr;
lv_obj_t *g_ov_temp_arc   = nullptr;
lv_obj_t *g_ov_tab_noz    = nullptr;
lv_obj_t *g_ov_lbl_noz    = nullptr;
lv_obj_t *g_ov_tab_bed    = nullptr;
lv_obj_t *g_ov_lbl_bed    = nullptr;
lv_obj_t *g_ov_tab_chm    = nullptr;
lv_obj_t *g_ov_lbl_chm    = nullptr;
lv_obj_t *g_ov_temp_live  = nullptr;
lv_obj_t *g_ov_temp_tgt   = nullptr;
HeaterSel g_heater        = HeaterSel::Nozzle;
int16_t   g_pending_tgt   = 0;

// --- Overlay: Confirm Reboot ---
lv_obj_t *g_ov_reboot_layer = nullptr;
lv_obj_t *g_ov_reboot_title = nullptr;
lv_obj_t *g_ov_reboot_sub   = nullptr;

// --- Overlay: Device Info ---
lv_obj_t *g_ov_info_layer = nullptr;
lv_obj_t *g_ov_info_title = nullptr;
lv_obj_t *g_ov_info_fw    = nullptr;
lv_obj_t *g_ov_info_klip  = nullptr;
lv_obj_t *g_ov_info_host  = nullptr;
lv_obj_t *g_ov_info_link  = nullptr;
lv_obj_t *g_ov_info_fs    = nullptr;

bool is_light_hex(uint32_t hex) {
    const uint32_t r = (hex >> 16) & 0xFFU;
    const uint32_t g = (hex >> 8) & 0xFFU;
    const uint32_t b = hex & 0xFFU;
    return ((r * 299U + g * 587U + b * 114U) / 1000U) >= 145U;
}

lv_color_t dim_hex(uint32_t hex, float scale) {
    return lv_color_make(
        static_cast<uint8_t>(((hex >> 16) & 0xFFU) * scale),
        static_cast<uint8_t>(((hex >> 8) & 0xFFU) * scale),
        static_cast<uint8_t>((hex & 0xFFU) * scale)
    );
}

lv_color_t contrast_on_fill(lv_color_t fill_col) {
    const uint32_t c = lv_color_to32(fill_col);
    const uint32_t r = (c >> 16) & 0xFFU;
    const uint32_t g = (c >> 8) & 0xFFU;
    const uint32_t b = c & 0xFFU;
    return (((r * 299U + g * 587U + b * 114U) / 1000U) >= 165U)
        ? lv_color_hex(0x0F172A)
        : lv_color_hex(0xFFFFFF);
}

void compute_palette(const DeviceConfig &cfg) {
    g_is_light      = is_light_hex(cfg.bg_hex);
    g_col_bg        = lv_color_hex(cfg.bg_hex);
    g_col_text      = g_is_light ? lv_color_hex(0x0F172A) : lv_color_hex(0xFFFFFF);
    g_col_muted     = g_is_light ? lv_color_hex(0x475569) : lv_color_hex(0x94A3B8);
    g_col_surface   = g_is_light ? lv_color_hex(0xE8EDF4) : lv_color_hex(0x181D29);
    g_col_accent    = (g_is_light && is_light_hex(cfg.accent_hex)) ? dim_hex(cfg.accent_hex, 0.55f) : lv_color_hex(cfg.accent_hex);
    g_col_value     = (g_is_light && is_light_hex(cfg.value_hex))  ? dim_hex(cfg.value_hex,  0.52f) : lv_color_hex(cfg.value_hex);
    g_col_bed       = (g_is_light && is_light_hex(cfg.bed_hex))    ? dim_hex(cfg.bed_hex,    0.55f) : lv_color_hex(cfg.bed_hex);
    g_col_accent_dk = g_is_light ? lv_color_hex(0xD5DCE6) : dim_hex(cfg.accent_hex, 0.25f);
    g_col_ok        = g_is_light ? lv_color_hex(0x15803D) : lv_color_hex(0x22C55E);
    g_col_warn      = g_is_light ? lv_color_hex(0xB45309) : lv_color_hex(0xF59E0B);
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
        default: return g_col_muted;
    }
}

void set_hidden(lv_obj_t *obj, bool hidden) {
    if (!obj) return;
    if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

bool btn_debounce() {
    const uint32_t now = millis();
    if ((now - g_last_btn_ms) < 220) return false;
    g_last_btn_ms = now;
    return true;
}

void emit_action(const char *act, const char *extra_json = nullptr) {
    if (g_action_cb) g_action_cb(act, extra_json);
}

void notify_cfg_changed(bool reboot_requested) {
    if (g_cfg_ptr) g_cfg_cache = *g_cfg_ptr;
    if (g_cfg_cb) g_cfg_cb(reboot_requested);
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

void apply_medallion_style(const MedallionRef &m) {
    const lv_color_t col = role_color(m.role);
    const lv_color_t fg_solid = contrast_on_fill(col);
    lv_obj_set_style_bg_color(m.btn, m.solid ? col : g_col_surface, 0);
    lv_obj_set_style_border_color(m.btn, col, 0);
    lv_obj_set_style_bg_color(m.btn, m.solid ? g_col_text : col, LV_STATE_PRESSED);
    if (m.icon) lv_obj_set_style_text_color(m.icon, m.solid ? fg_solid : col, 0);
    if (m.lbl)  lv_obj_set_style_text_color(m.lbl,  m.solid ? fg_solid : g_col_text, 0);
}

lv_obj_t *make_medallion(
    lv_obj_t *parent,
    int16_t sz,
    int16_t x,
    int16_t y,
    const char *icon_txt,
    const char *label_txt,
    uint8_t role,
    bool solid,
    lv_event_cb_t cb,
    void *user_data = nullptr,
    lv_obj_t **out_icon = nullptr,
    lv_obj_t **out_lbl = nullptr
) {
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, sz, sz);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, solid ? 0 : 3, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);

    lv_obj_t *ico = lv_label_create(b);
    lv_obj_set_style_text_font(ico, (sz >= 60) ? &lv_font_montserrat_24 : &lv_font_montserrat_20, 0);
    lv_label_set_text(ico, icon_txt);
    lv_obj_align(ico, LV_ALIGN_CENTER, 0, (label_txt && label_txt[0]) ? -10 : 0);

    lv_obj_t *lbl = nullptr;
    if (label_txt && label_txt[0]) {
        lbl = lv_label_create(b);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
        lv_label_set_text(lbl, label_txt);
        lv_obj_align(lbl, LV_ALIGN_CENTER, 0, 14);
    }

    MedallionRef ref = {b, ico, lbl, role, solid};
    apply_medallion_style(ref);
    if (g_med_count < MAX_MEDALLIONS) g_meds[g_med_count++] = ref;
    if (out_icon) *out_icon = ico;
    if (out_lbl)  *out_lbl  = lbl;
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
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
    if (register_ref && g_pill_count < MAX_PILLS) g_pills[g_pill_count++] = {b, l, role};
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
    if (sel == HeaterSel::Bed) return 130;
    if (sel == HeaterSel::Chamber) return 80;
    return 320;
}

float heater_current_temp(HeaterSel sel) {
    if (sel == HeaterSel::Bed) return g_state_cache.bed_temp;
    if (sel == HeaterSel::Chamber) return g_state_cache.chamber_temp;
    return g_state_cache.nozzle_temp;
}

int16_t heater_live_target(HeaterSel sel) {
    if (sel == HeaterSel::Bed) return static_cast<int16_t>(lroundf(g_state_cache.bed_target));
    if (sel == HeaterSel::Chamber) return static_cast<int16_t>(lroundf(g_state_cache.chamber_target));
    return static_cast<int16_t>(lroundf(g_state_cache.nozzle_target));
}

// --- Dynamic Refresh Helpers ---

void refresh_p1_temps() {
    if (!g_p1_noz_val) return;
    char buf[28];

    if (g_state_cache.has_data) {
        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", g_state_cache.nozzle_temp);
        lv_label_set_text(g_p1_noz_val, buf);
        if (g_state_cache.nozzle_target > 0.5f) snprintf(buf, sizeof(buf), "/%.0f\xC2\xB0", g_state_cache.nozzle_target);
        else snprintf(buf, sizeof(buf), "OFF");
        lv_label_set_text(g_p1_noz_tgt, buf);

        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", g_state_cache.bed_temp);
        lv_label_set_text(g_p1_bed_val, buf);
        if (g_state_cache.bed_target > 0.5f) snprintf(buf, sizeof(buf), "/%.0f\xC2\xB0", g_state_cache.bed_target);
        else snprintf(buf, sizeof(buf), "OFF");
        lv_label_set_text(g_p1_bed_tgt, buf);
    } else {
        lv_label_set_text(g_p1_noz_val, "--");
        lv_label_set_text(g_p1_noz_tgt, "NOZ");
        lv_label_set_text(g_p1_bed_val, "--");
        lv_label_set_text(g_p1_bed_tgt, "BED");
    }

    const bool has_chm = (g_state_cache.caps & KNOMI_CAP_CHAMBER_HEATER) != 0;
    set_hidden(g_p1_chm_btn, !has_chm);
    if (has_chm) {
        snprintf(buf, sizeof(buf), "CHM %.0f\xC2\xB0", g_state_cache.chamber_temp);
        lv_label_set_text(g_p1_chm_lbl, buf);
        lv_obj_set_size(g_p1_chm_btn, 76, 28);
        lv_obj_align(g_p1_chm_btn, LV_ALIGN_CENTER, -40, 52);
        lv_obj_set_size(g_p1_cool, 72, 28);
        lv_obj_align(g_p1_cool, LV_ALIGN_CENTER, 40, 52);
    } else {
        lv_obj_set_size(g_p1_cool, 108, 28);
        lv_obj_align(g_p1_cool, LV_ALIGN_CENTER, 0, 52);
    }
}

void refresh_p2_extrude() {
    style_active_pill(g_ext_d10, g_ext_l10, g_ext_dist == 10, g_col_accent, g_col_muted);
    style_active_pill(g_ext_d25, g_ext_l25, g_ext_dist == 25, g_col_accent, g_col_muted);
    style_active_pill(g_ext_d50, g_ext_l50, g_ext_dist == 50, g_col_accent, g_col_muted);

    const bool can_ext = (g_state_cache.caps & KNOMI_CAP_CAN_EXTRUDE) != 0;
    const bool ctrl_ok = (g_state_cache.caps & KNOMI_CAP_CONTROL_ENABLED) != 0;
    const bool allow_ext = can_ext && ctrl_ok && !g_stale_cache;
    if (g_ext_ret) { if (allow_ext) lv_obj_clear_state(g_ext_ret, LV_STATE_DISABLED); else lv_obj_add_state(g_ext_ret, LV_STATE_DISABLED); }
    if (g_ext_ext) { if (allow_ext) lv_obj_clear_state(g_ext_ext, LV_STATE_DISABLED); else lv_obj_add_state(g_ext_ext, LV_STATE_DISABLED); }

    if (g_p2_status) {
        char buf[32];
        if (!ctrl_ok) {
            lv_label_set_text(g_p2_status, "READ-ONLY MODE");
            lv_obj_set_style_text_color(g_p2_status, g_col_warn, 0);
        } else if (!can_ext) {
            snprintf(buf, sizeof(buf), "COLD %.0f\xC2\xB0", g_state_cache.nozzle_temp);
            lv_label_set_text(g_p2_status, buf);
            lv_obj_set_style_text_color(g_p2_status, g_col_warn, 0);
        } else {
            snprintf(buf, sizeof(buf), "NOZ %.0f\xC2\xB0 READY", g_state_cache.nozzle_temp);
            lv_label_set_text(g_p2_status, buf);
            lv_obj_set_style_text_color(g_p2_status, g_col_ok, 0);
        }
    }

    set_hidden(g_ext_unload, (g_state_cache.caps & KNOMI_CAP_UNLOAD_MACRO) == 0);
    set_hidden(g_ext_load,   (g_state_cache.caps & KNOMI_CAP_LOAD_MACRO) == 0);
}

void refresh_p3_move() {
    const bool has_qgl   = (g_state_cache.caps & KNOMI_CAP_QGL) != 0;
    const bool has_ztilt = (g_state_cache.caps & KNOMI_CAP_ZTILT) != 0;
    const bool has_mesh  = (g_state_cache.caps & KNOMI_CAP_BED_MESH) != 0;
    if (g_move_lbl_lvl) {
        lv_label_set_text(g_move_lbl_lvl, has_qgl ? "QGL" : (has_ztilt ? "Z-TILT" : "LEVEL"));
    }
    if (g_move_level) { if (has_qgl || has_ztilt) lv_obj_clear_state(g_move_level, LV_STATE_DISABLED); else lv_obj_add_state(g_move_level, LV_STATE_DISABLED); }
    if (g_move_mesh)  { if (has_mesh) lv_obj_clear_state(g_move_mesh, LV_STATE_DISABLED); else lv_obj_add_state(g_move_mesh, LV_STATE_DISABLED); }
}

void refresh_p4_settings() {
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
    if (g_set_lbl_gif) lv_label_set_text(g_set_lbl_gif, c.use_gifs ? "GIF ON" : "GIF OFF");
    if (g_set_lbl_slp) {
        if (c.sleep_min == 0) snprintf(buf, sizeof(buf), "SLP OFF");
        else snprintf(buf, sizeof(buf), "SLP %um", static_cast<unsigned>(c.sleep_min));
        lv_label_set_text(g_set_lbl_slp, buf);
    }
}

void refresh_ov_print() {
    const bool paused = (strcmp(g_state_cache.print_state, "paused") == 0);
    if (g_ov_prt_arc) {
        lv_obj_set_style_arc_color(g_ov_prt_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_ov_prt_arc, paused ? g_col_warn : g_col_accent, LV_PART_INDICATOR);
        lv_arc_set_value(g_ov_prt_arc, static_cast<int32_t>(lroundf(g_state_cache.progress * 1000.0f)));
    }
    if (g_ov_prt_title) {
        lv_label_set_text(g_ov_prt_title, paused ? "PAUSED" : "PRINTING");
        lv_obj_set_style_text_color(g_ov_prt_title, paused ? g_col_warn : g_col_value, 0);
    }
    if (g_ov_prt_sub) {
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
        lv_label_set_text(g_ov_prt_sub, buf);
        lv_obj_set_style_text_color(g_ov_prt_sub, g_col_muted, 0);
    }
    const lv_color_t pcol = paused ? g_col_ok : g_col_warn;
    const lv_color_t fg = contrast_on_fill(pcol);
    if (g_ov_prt_btn_pause) lv_obj_set_style_bg_color(g_ov_prt_btn_pause, pcol, 0);
    if (g_ov_prt_ico_pause) {
        lv_label_set_text(g_ov_prt_ico_pause, paused ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
        lv_obj_set_style_text_color(g_ov_prt_ico_pause, fg, 0);
    }
    if (g_ov_prt_lbl_pause) {
        lv_label_set_text(g_ov_prt_lbl_pause, paused ? "RESUME" : "PAUSE");
        lv_obj_set_style_text_color(g_ov_prt_lbl_pause, fg, 0);
    }
}

void refresh_ov_temp_dial() {
    if (!g_ov_temp_tgt) return;
    const bool has_chm = (g_state_cache.caps & KNOMI_CAP_CHAMBER_HEATER) != 0;
    set_hidden(g_ov_tab_chm, !has_chm);
    if (has_chm) {
        lv_obj_set_size(g_ov_tab_noz, 44, 24);
        lv_obj_set_size(g_ov_tab_bed, 44, 24);
        lv_obj_align(g_ov_tab_noz, LV_ALIGN_CENTER, -46, -62);
        lv_obj_align(g_ov_tab_bed, LV_ALIGN_CENTER,   0, -62);
        lv_obj_align(g_ov_tab_chm, LV_ALIGN_CENTER,  46, -62);
    } else {
        lv_obj_set_size(g_ov_tab_noz, 50, 24);
        lv_obj_set_size(g_ov_tab_bed, 50, 24);
        lv_obj_align(g_ov_tab_noz, LV_ALIGN_CENTER, -30, -62);
        lv_obj_align(g_ov_tab_bed, LV_ALIGN_CENTER,  30, -62);
    }
    if (!has_chm && g_heater == HeaterSel::Chamber) {
        g_heater = HeaterSel::Nozzle;
        g_pending_tgt = heater_live_target(g_heater);
    }
    style_active_pill(g_ov_tab_noz, g_ov_lbl_noz, g_heater == HeaterSel::Nozzle,  g_col_accent, g_col_accent);
    style_active_pill(g_ov_tab_bed, g_ov_lbl_bed, g_heater == HeaterSel::Bed,     g_col_bed,    g_col_bed);
    style_active_pill(g_ov_tab_chm, g_ov_lbl_chm, g_heater == HeaterSel::Chamber, g_col_value,  g_col_value);

    const lv_color_t hcol = (g_heater == HeaterSel::Bed) ? g_col_bed
        : ((g_heater == HeaterSel::Chamber) ? g_col_value : g_col_accent);
    const int16_t max_t = heater_max_temp(g_heater);
    if (g_ov_temp_arc) {
        const int32_t v = (max_t > 0) ? static_cast<int32_t>((static_cast<int32_t>(g_pending_tgt) * 1000L) / max_t) : 0;
        lv_obj_set_style_arc_color(g_ov_temp_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_ov_temp_arc, hcol, LV_PART_INDICATOR);
        lv_arc_set_value(g_ov_temp_arc, v);
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "NOW %.0f\xC2\xB0", heater_current_temp(g_heater));
    lv_label_set_text(g_ov_temp_live, buf);
    lv_obj_set_style_text_color(g_ov_temp_live, g_col_muted, 0);
    if (g_pending_tgt > 0) snprintf(buf, sizeof(buf), "%d\xC2\xB0", static_cast<int>(g_pending_tgt));
    else snprintf(buf, sizeof(buf), "OFF");
    lv_label_set_text(g_ov_temp_tgt, buf);
    lv_obj_set_style_text_color(g_ov_temp_tgt, g_col_value, 0);
}

void refresh_ov_info(bool refresh_fs) {
    char buf[40];
    if (g_ov_info_fw) {
        lv_label_set_text(g_ov_info_fw, "FW v" KNOMI_FW_VERSION);
        lv_obj_set_style_text_color(g_ov_info_fw, g_col_value, 0);
    }
    if (g_ov_info_klip) {
        snprintf(buf, sizeof(buf), "KLIPPER: %s", g_state_cache.klipper_state[0] ? g_state_cache.klipper_state : "offline");
        lv_label_set_text(g_ov_info_klip, buf);
        lv_obj_set_style_text_color(g_ov_info_klip, g_col_text, 0);
    }
    if (g_ov_info_host) {
        lv_label_set_text(g_ov_info_host, g_state_cache.host_url[0] ? g_state_cache.host_url : "USB 115200");
        lv_obj_set_style_text_color(g_ov_info_host, g_col_bed, 0);
    }
    if (g_ov_info_link) {
        snprintf(buf, sizeof(buf), "OK:%lu   BAD:%lu",
                 static_cast<unsigned long>(g_state_cache.ok_frames),
                 static_cast<unsigned long>(g_state_cache.bad_frames));
        lv_label_set_text(g_ov_info_link, buf);
        lv_obj_set_style_text_color(g_ov_info_link, g_col_muted, 0);
    }
    if (g_ov_info_fs && refresh_fs) {
        uint32_t used_kb = 0, total_kb = 0;
        uint16_t count = 0;
        gif_manager_storage_stats(used_kb, total_kb, count);
        snprintf(buf, sizeof(buf), "FS: %lu/%lu KB (%u GIF)",
                 static_cast<unsigned long>(used_kb),
                 static_cast<unsigned long>(total_kb),
                 static_cast<unsigned>(count));
        lv_label_set_text(g_ov_info_fs, buf);
        lv_obj_set_style_text_color(g_ov_info_fs, g_col_muted, 0);
    }
}

void show_overlay(Overlay ov) {
    g_overlay = ov;
    const bool open = (ov != Overlay::None);
    set_hidden(g_ov_root, !open);
    if (!open) return;

    lv_obj_move_foreground(g_ov_root);
    set_hidden(g_ov_ring, (ov == Overlay::PrintControl || ov == Overlay::TempDial));
    set_hidden(g_ov_prt_layer,    ov != Overlay::PrintControl);
    set_hidden(g_ov_cancel_layer, ov != Overlay::ConfirmCancel);
    set_hidden(g_ov_temp_layer,   ov != Overlay::TempDial);
    set_hidden(g_ov_reboot_layer, ov != Overlay::ConfirmReboot);
    set_hidden(g_ov_info_layer,   ov != Overlay::Info);

    if (ov == Overlay::PrintControl) refresh_ov_print();
    else if (ov == Overlay::TempDial) refresh_ov_temp_dial();
    else if (ov == Overlay::Info) refresh_ov_info(true);
}

void open_temp_dial(HeaterSel sel, bool return_to_print) {
    g_heater = sel;
    g_temp_return_print = return_to_print;
    g_pending_tgt = heater_live_target(sel);
    if (g_pending_tgt == 0) {
        if (sel == HeaterSel::Nozzle) g_pending_tgt = static_cast<int16_t>(g_cfg_cache.pla_noz);
        else if (sel == HeaterSel::Bed) g_pending_tgt = static_cast<int16_t>(g_cfg_cache.pla_bed);
        else g_pending_tgt = 45;
    }
    show_overlay(Overlay::TempDial);
}

// --- Event Handlers ---

void on_simple_action(lv_event_t *e) {
    if (!btn_debounce()) return;
    const char *act = static_cast<const char *>(lv_event_get_user_data(e));
    if (act) emit_action(act);
}

void on_open_temp_circle(lv_event_t *e) {
    if (!btn_debounce()) return;
    const HeaterSel sel = static_cast<HeaterSel>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    open_temp_dial(sel, false);
}

void on_ext_dist(lv_event_t *e) {
    if (!btn_debounce()) return;
    g_ext_dist = static_cast<int16_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    refresh_p2_extrude();
}

void on_ext_move(lv_event_t *e) {
    if (!btn_debounce()) return;
    const int dist = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)) * g_ext_dist);
    char extra[64];
    snprintf(extra, sizeof(extra), "\"dist\":%d,\"speed\":300", dist);
    emit_action("extrude", extra);
}

void on_set_bl(lv_event_t *e) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    int v = static_cast<int>(g_cfg_ptr->brightness) + static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    if (v < 1) v = 1;
    if (v > 16) v = 16;
    g_cfg_ptr->brightness = static_cast<uint8_t>(v);
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_set_rot(lv_event_t *) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    g_cfg_ptr->rotation = static_cast<uint8_t>((g_cfg_ptr->rotation + 1U) % 4U);
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_set_gif(lv_event_t *) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    g_cfg_ptr->use_gifs = !g_cfg_ptr->use_gifs;
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_set_sleep(lv_event_t *) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    const uint8_t cur = g_cfg_ptr->sleep_min;
    if (cur == 0) g_cfg_ptr->sleep_min = 5;
    else if (cur <= 5) g_cfg_ptr->sleep_min = 10;
    else if (cur <= 10) g_cfg_ptr->sleep_min = 30;
    else g_cfg_ptr->sleep_min = 0;
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_open_info(lv_event_t *) {
    if (!btn_debounce()) return;
    show_overlay(Overlay::Info);
}

void on_ask_reboot(lv_event_t *) {
    if (!btn_debounce()) return;
    show_overlay(Overlay::ConfirmReboot);
}

void on_reboot_yes(lv_event_t *) {
    if (!btn_debounce()) return;
    show_overlay(Overlay::None);
    notify_cfg_changed(true);
}

void on_ov_close(lv_event_t *) {
    if (!btn_debounce()) return;
    ui_menu_close_overlay();
}

void on_prt_pause_toggle(lv_event_t *) {
    if (!btn_debounce()) return;
    emit_action((strcmp(g_state_cache.print_state, "paused") == 0) ? "resume" : "pause");
}

void on_prt_temp(lv_event_t *) {
    if (!btn_debounce()) return;
    open_temp_dial(HeaterSel::Nozzle, true);
}

void on_prt_ask_cancel(lv_event_t *) {
    if (!btn_debounce()) return;
    show_overlay(Overlay::ConfirmCancel);
}

void on_cancel_keep(lv_event_t *) {
    if (!btn_debounce()) return;
    show_overlay(Overlay::PrintControl);
}

void on_cancel_stop(lv_event_t *) {
    if (!btn_debounce()) return;
    emit_action("cancel");
    show_overlay(Overlay::None);
}

void on_heater_tab(lv_event_t *e) {
    if (!btn_debounce()) return;
    g_heater = static_cast<HeaterSel>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    g_pending_tgt = heater_live_target(g_heater);
    refresh_ov_temp_dial();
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
    int32_t next = static_cast<int32_t>(g_pending_tgt) + step;
    const int32_t hi = heater_max_temp(g_heater);
    if (next < 0) next = 0;
    if (next > hi) next = hi;
    g_pending_tgt = static_cast<int16_t>(next);
    refresh_ov_temp_dial();
}

void on_temp_preset(lv_event_t *e) {
    if (!btn_debounce()) return;
    const uintptr_t idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
    if (idx == 3) {
        g_pending_tgt = 0;
        refresh_ov_temp_dial();
        const char *hname = (g_heater == HeaterSel::Bed) ? "heater_bed" : ((g_heater == HeaterSel::Chamber) ? "chamber" : "extruder");
        char extra[64];
        snprintf(extra, sizeof(extra), "\"heater\":\"%s\",\"target\":0", hname);
        emit_action("set_temp", extra);
        return;
    }
    uint16_t noz = g_cfg_cache.pla_noz, bed = g_cfg_cache.pla_bed;
    if (idx == 1) { noz = g_cfg_cache.petg_noz; bed = g_cfg_cache.petg_bed; }
    else if (idx == 2) { noz = g_cfg_cache.abs_noz; bed = g_cfg_cache.abs_bed; }
    g_pending_tgt = (g_heater == HeaterSel::Bed) ? static_cast<int16_t>(bed) : static_cast<int16_t>(noz);
    refresh_ov_temp_dial();
    char extra[64];
    snprintf(extra, sizeof(extra), "\"nozzle\":%u,\"bed\":%u", static_cast<unsigned>(noz), static_cast<unsigned>(bed));
    emit_action("preheat", extra);
}

void on_temp_set(lv_event_t *) {
    if (!btn_debounce()) return;
    const char *hname = (g_heater == HeaterSel::Bed) ? "heater_bed" : ((g_heater == HeaterSel::Chamber) ? "chamber" : "extruder");
    char extra[64];
    snprintf(extra, sizeof(extra), "\"heater\":\"%s\",\"target\":%d", hname, static_cast<int>(g_pending_tgt));
    emit_action("set_temp", extra);
}

// --- Build 4 Carousel Pages + 5 Modal Overlays ---

void build_page1_temps() {
    g_p1_layer = make_sublayer(g_pages_root);
    g_p1_title = make_lbl(g_p1_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "TEMP");

    // Two giant 76x76 circular gauge buttons (outer R = 82.7px)
    auto make_heater_orb = [](int16_t x, uint8_t role, HeaterSel sel, lv_obj_t **out_val, lv_obj_t **out_tgt) -> lv_obj_t * {
        lv_obj_t *b = lv_btn_create(g_p1_layer);
        lv_obj_set_size(b, 76, 76);
        lv_obj_align(b, LV_ALIGN_CENTER, x, -8);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, g_col_surface, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 4, 0);
        lv_obj_set_style_border_color(b, role_color(role), 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_add_event_cb(b, on_open_temp_circle, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(sel)));

        *out_val = make_lbl(b, &lv_font_montserrat_24, g_col_text, LV_ALIGN_CENTER, 0, -8, "--");
        *out_tgt = make_lbl(b, &lv_font_montserrat_12, role_color(role), LV_ALIGN_CENTER, 0, 16, "OFF");
        return b;
    };

    g_p1_noz_btn = make_heater_orb(-44, 0, HeaterSel::Nozzle, &g_p1_noz_val, &g_p1_noz_tgt);
    g_p1_bed_btn = make_heater_orb( 44, 1, HeaterSel::Bed,    &g_p1_bed_val, &g_p1_bed_tgt);

    g_p1_chm_btn = make_pill(g_p1_layer, 76, 28, -40, 52, "CHM --", &lv_font_montserrat_12, 2, on_open_temp_circle, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Chamber)), &g_p1_chm_lbl);
    g_p1_cool    = make_pill(g_p1_layer, 72, 28,  40, 52, "COOL",   &lv_font_montserrat_12, 4, on_simple_action, const_cast<char *>("cooldown"));
}

void build_page2_extrude() {
    g_p2_layer  = make_sublayer(g_pages_root);
    g_p2_title  = make_lbl(g_p2_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "EXTRUDE");
    g_p2_status = make_lbl(g_p2_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -58, "NOZ --");

    g_ext_d10 = make_pill(g_p2_layer, 46, 24, -50, -34, "10mm", &lv_font_montserrat_12, 3, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(10)), &g_ext_l10, false);
    g_ext_d25 = make_pill(g_p2_layer, 46, 24,   0, -34, "25mm", &lv_font_montserrat_12, 3, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(25)), &g_ext_l25, false);
    g_ext_d50 = make_pill(g_p2_layer, 46, 24,  50, -34, "50mm", &lv_font_montserrat_12, 3, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(50)), &g_ext_l50, false);

    // Bold filled BTT 64x64 medallions (outer R = 76.7px)
    g_ext_ret = make_medallion(g_p2_layer, 64, -44, 8, LV_SYMBOL_UP,   "RET", 1, true, on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    g_ext_ext = make_medallion(g_p2_layer, 64,  44, 8, LV_SYMBOL_DOWN, "EXT", 0, true, on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    g_ext_unload = make_pill(g_p2_layer, 60, 24, -35, 56, "UNLOAD", &lv_font_montserrat_12, 5, on_simple_action, const_cast<char *>("unload_filament"));
    g_ext_load   = make_pill(g_p2_layer, 60, 24,  35, 56, "LOAD",   &lv_font_montserrat_12, 4, on_simple_action, const_cast<char *>("load_filament"));
}

void build_page3_move() {
    g_p3_layer = make_sublayer(g_pages_root);
    g_p3_title = make_lbl(g_p3_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "MOVE");

    // 4 bold 62x62 circular buttons (outer R = 82.6px)
    make_medallion(g_p3_layer,                62, -42, -26, LV_SYMBOL_HOME,    "HOME",   0, true,  on_simple_action, const_cast<char *>("home"));
    g_move_level = make_medallion(g_p3_layer, 62,  42, -26, LV_SYMBOL_REFRESH, "Z-TILT", 1, true,  on_simple_action, const_cast<char *>("level"), nullptr, &g_move_lbl_lvl);
    g_move_mesh  = make_medallion(g_p3_layer, 62, -42,  34, LV_SYMBOL_LIST,    "MESH",   2, false, on_simple_action, const_cast<char *>("bed_mesh"));
    make_medallion(g_p3_layer,                62,  42,  34, LV_SYMBOL_POWER,   "M84",    3, false, on_simple_action, const_cast<char *>("motors_off"));
}

void build_page4_settings() {
    g_p4_layer = make_sublayer(g_pages_root);
    g_p4_title = make_lbl(g_p4_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "SETTINGS");

    make_pill(g_p4_layer, 38, 30, -56, -40, LV_SYMBOL_MINUS, &lv_font_montserrat_14, 3, on_set_bl, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    g_set_bl_val = make_lbl(g_p4_layer, &lv_font_montserrat_14, g_col_text, LV_ALIGN_CENTER, 0, -40, "BL 16/16");
    make_pill(g_p4_layer, 38, 30,  56, -40, LV_SYMBOL_PLUS,  &lv_font_montserrat_14, 0, on_set_bl, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    make_pill(g_p4_layer, 74, 34, -41, -2, "ROT 0\xC2\xB0", &lv_font_montserrat_12, 1, on_set_rot, nullptr, &g_set_lbl_rot);
    make_pill(g_p4_layer, 74, 34,  41, -2, "GIF ON",        &lv_font_montserrat_12, 2, on_set_gif, nullptr, &g_set_lbl_gif);

    make_pill(g_p4_layer, 74, 30, -41, 36, "SLP OFF", &lv_font_montserrat_12, 3, on_set_sleep, nullptr, &g_set_lbl_slp);
    make_pill(g_p4_layer, 74, 30,  41, 36, "INFO",    &lv_font_montserrat_12, 1, on_open_info);

    make_pill(g_p4_layer, 74, 24, 0, 70, "REBOOT", &lv_font_montserrat_12, 5, on_ask_reboot);
}

void build_ov_print() {
    g_ov_prt_layer = make_sublayer(g_ov_root);
    g_ov_prt_arc   = make_ring_arc(g_ov_prt_layer, 206, 7, 270, 360);
    g_ov_prt_title = make_lbl(g_ov_prt_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "PRINTING");
    g_ov_prt_sub   = make_lbl(g_ov_prt_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -58, "0%");

    g_ov_prt_btn_pause = make_medallion(g_ov_prt_layer, 62, -42, -16, LV_SYMBOL_PAUSE,  "PAUSE",  5, true,  on_prt_pause_toggle, nullptr, &g_ov_prt_ico_pause, &g_ov_prt_lbl_pause);
    make_medallion(g_ov_prt_layer,                      62,  42, -16, LV_SYMBOL_CHARGE, "TEMP",   0, false, on_prt_temp);
    make_medallion(g_ov_prt_layer,                      64,   0,  38, LV_SYMBOL_CLOSE,  "CANCEL", 6, true,  on_prt_ask_cancel);

    make_pill(g_ov_prt_layer, 68, 24, 0, 82, "CLOSE", &lv_font_montserrat_12, 3, on_ov_close);
}

void build_ov_cancel() {
    g_ov_cancel_layer = make_sublayer(g_ov_root);
    g_ov_cancel_title = make_lbl(g_ov_cancel_layer, &lv_font_montserrat_16, g_col_err,   LV_ALIGN_CENTER, 0, -52, LV_SYMBOL_WARNING " CANCEL?");
    g_ov_cancel_sub   = make_lbl(g_ov_cancel_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -28, "Stop active print");

    make_medallion(g_ov_cancel_layer, 64, -44, 18, LV_SYMBOL_LEFT,  "KEEP", 4, true, on_cancel_keep);
    make_medallion(g_ov_cancel_layer, 64,  44, 18, LV_SYMBOL_CLOSE, "STOP", 6, true, on_cancel_stop);
}

void build_ov_temp_dial() {
    g_ov_temp_layer = make_sublayer(g_ov_root);
    g_ov_temp_arc   = make_ring_arc(g_ov_temp_layer, 206, 9, 135, 270);

    g_ov_tab_noz = make_pill(g_ov_temp_layer, 44, 24, -46, -62, "NOZ", &lv_font_montserrat_12, 0, on_heater_tab, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Nozzle)),  &g_ov_lbl_noz, false);
    g_ov_tab_bed = make_pill(g_ov_temp_layer, 44, 24,   0, -62, "BED", &lv_font_montserrat_12, 1, on_heater_tab, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Bed)),     &g_ov_lbl_bed, false);
    g_ov_tab_chm = make_pill(g_ov_temp_layer, 44, 24,  46, -62, "CHM", &lv_font_montserrat_12, 2, on_heater_tab, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Chamber)), &g_ov_lbl_chm, false);

    g_ov_temp_live = make_lbl(g_ov_temp_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -34, "NOW --");
    g_ov_temp_tgt  = make_lbl(g_ov_temp_layer, &lv_font_montserrat_28, g_col_value, LV_ALIGN_CENTER, 0,  -6, "OFF");

    lv_obj_t *b_minus = make_medallion(g_ov_temp_layer, 46, -62, -6, LV_SYMBOL_MINUS, "", 3, true, nullptr);
    lv_obj_add_event_cb(b_minus, on_temp_dial, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    lv_obj_add_event_cb(b_minus, on_temp_dial, LV_EVENT_LONG_PRESSED_REPEAT, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));

    lv_obj_t *b_plus = make_medallion(g_ov_temp_layer, 46, 62, -6, LV_SYMBOL_PLUS, "", 0, true, nullptr);
    lv_obj_add_event_cb(b_plus, on_temp_dial, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(1)));
    lv_obj_add_event_cb(b_plus, on_temp_dial, LV_EVENT_LONG_PRESSED_REPEAT, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    make_pill(g_ov_temp_layer, 44, 26, -48, 34, "PLA",  &lv_font_montserrat_12, 2, on_temp_preset, reinterpret_cast<void *>(static_cast<uintptr_t>(0)));
    make_pill(g_ov_temp_layer, 44, 26,   0, 34, "PETG", &lv_font_montserrat_12, 1, on_temp_preset, reinterpret_cast<void *>(static_cast<uintptr_t>(1)));
    make_pill(g_ov_temp_layer, 44, 26,  48, 34, "ABS",  &lv_font_montserrat_12, 0, on_temp_preset, reinterpret_cast<void *>(static_cast<uintptr_t>(2)));

    make_pill(g_ov_temp_layer, 44, 26, -46, 68, LV_SYMBOL_LEFT, &lv_font_montserrat_14, 3, on_ov_close);
    make_pill(g_ov_temp_layer, 42, 26,   0, 68, "OFF",          &lv_font_montserrat_12, 5, on_temp_preset, reinterpret_cast<void *>(static_cast<uintptr_t>(3)));
    make_pill(g_ov_temp_layer, 44, 26,  46, 68, LV_SYMBOL_OK,   &lv_font_montserrat_14, 4, on_temp_set);
}

void build_ov_reboot() {
    g_ov_reboot_layer = make_sublayer(g_ov_root);
    g_ov_reboot_title = make_lbl(g_ov_reboot_layer, &lv_font_montserrat_16, g_col_warn,  LV_ALIGN_CENTER, 0, -48, "REBOOT?");
    g_ov_reboot_sub   = make_lbl(g_ov_reboot_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -24, "Print is unaffected");

    make_medallion(g_ov_reboot_layer, 64, -44, 18, LV_SYMBOL_LEFT,    "NO",  3, true, on_ov_close);
    make_medallion(g_ov_reboot_layer, 64,  44, 18, LV_SYMBOL_REFRESH, "YES", 5, true, on_reboot_yes);
}

void build_ov_info() {
    g_ov_info_layer = make_sublayer(g_ov_root);
    g_ov_info_title = make_lbl(g_ov_info_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_CENTER, 0, -76, "DEVICE INFO");
    g_ov_info_fw    = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_value, LV_ALIGN_CENTER, 0, -48, "FW v" KNOMI_FW_VERSION);
    g_ov_info_klip  = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_text,  LV_ALIGN_CENTER, 0, -28, "KLIPPER: --");
    g_ov_info_host  = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_bed,   LV_ALIGN_CENTER, 0,  -8, "USB 115200");
    g_ov_info_link  = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0,  12, "OK:0   BAD:0");
    g_ov_info_fs    = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0,  32, "FS: --");

    make_pill(g_ov_info_layer, 68, 26, 0, 72, "BACK", &lv_font_montserrat_12, 3, on_ov_close);
}

void retheme_all() {
    if (g_pages_ring) {
        lv_obj_set_style_arc_color(g_pages_ring, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_pages_ring, g_col_accent_dk, LV_PART_INDICATOR);
    }
    if (g_ov_root) lv_obj_set_style_bg_color(g_ov_root, g_col_bg, 0);
    if (g_ov_ring) {
        lv_obj_set_style_arc_color(g_ov_ring, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_ov_ring, g_col_accent_dk, LV_PART_INDICATOR);
    }

    for (size_t i = 0; i < g_med_count; ++i) apply_medallion_style(g_meds[i]);
    for (size_t i = 0; i < g_pill_count; ++i) {
        const PillRef &p = g_pills[i];
        const lv_color_t col = role_color(p.role);
        lv_obj_set_style_bg_color(p.btn, g_col_surface, 0);
        lv_obj_set_style_border_color(p.btn, col, 0);
        lv_obj_set_style_bg_color(p.btn, col, LV_STATE_PRESSED);
        if (p.lbl) lv_obj_set_style_text_color(p.lbl, g_col_text, 0);
    }

    if (g_p1_noz_btn) { lv_obj_set_style_bg_color(g_p1_noz_btn, g_col_surface, 0); lv_obj_set_style_border_color(g_p1_noz_btn, g_col_accent, 0); }
    if (g_p1_noz_val) lv_obj_set_style_text_color(g_p1_noz_val, g_col_text, 0);
    if (g_p1_noz_tgt) lv_obj_set_style_text_color(g_p1_noz_tgt, g_col_accent, 0);
    if (g_p1_bed_btn) { lv_obj_set_style_bg_color(g_p1_bed_btn, g_col_surface, 0); lv_obj_set_style_border_color(g_p1_bed_btn, g_col_bed, 0); }
    if (g_p1_bed_val) lv_obj_set_style_text_color(g_p1_bed_val, g_col_text, 0);
    if (g_p1_bed_tgt) lv_obj_set_style_text_color(g_p1_bed_tgt, g_col_bed, 0);

    if (g_p1_title) lv_obj_set_style_text_color(g_p1_title, g_col_value, 0);
    if (g_p2_title) lv_obj_set_style_text_color(g_p2_title, g_col_value, 0);
    if (g_p3_title) lv_obj_set_style_text_color(g_p3_title, g_col_value, 0);
    if (g_p4_title) lv_obj_set_style_text_color(g_p4_title, g_col_value, 0);
    if (g_ov_cancel_title) lv_obj_set_style_text_color(g_ov_cancel_title, g_col_err, 0);
    if (g_ov_cancel_sub)   lv_obj_set_style_text_color(g_ov_cancel_sub, g_col_muted, 0);
    if (g_ov_reboot_title) lv_obj_set_style_text_color(g_ov_reboot_title, g_col_warn, 0);
    if (g_ov_reboot_sub)   lv_obj_set_style_text_color(g_ov_reboot_sub, g_col_muted, 0);
    if (g_ov_info_title)   lv_obj_set_style_text_color(g_ov_info_title, g_col_value, 0);

    refresh_p1_temps();
    refresh_p2_extrude();
    refresh_p3_move();
    refresh_p4_settings();
    refresh_ov_print();
    refresh_ov_temp_dial();
    refresh_ov_info(false);
}

}  // namespace

void ui_menu_init(lv_obj_t *scr, DeviceConfig *cfg) {
    g_cfg_ptr = cfg;
    if (cfg) g_cfg_cache = *cfg;
    compute_palette(g_cfg_cache);
    g_med_count = 0;
    g_pill_count = 0;

    // Transparent carousel root so page dots remain visible on Pages 1..4
    g_pages_root = make_sublayer(scr);
    g_pages_ring = make_ring_arc(g_pages_root, 214, 4, 270, 360);
    lv_arc_set_value(g_pages_ring, 1000);

    build_page1_temps();
    build_page2_extrude();
    build_page3_move();
    build_page4_settings();
    set_hidden(g_pages_root, true);

    // Opaque modal overlay root (covers page dots cleanly)
    g_ov_root = lv_obj_create(scr);
    lv_obj_set_size(g_ov_root, 240, 240);
    lv_obj_center(g_ov_root);
    lv_obj_set_style_bg_color(g_ov_root, g_col_bg, 0);
    lv_obj_set_style_bg_opa(g_ov_root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_ov_root, 0, 0);
    lv_obj_set_style_pad_all(g_ov_root, 0, 0);
    lv_obj_clear_flag(g_ov_root, LV_OBJ_FLAG_SCROLLABLE);

    g_ov_ring = make_ring_arc(g_ov_root, 206, 3, 270, 360);
    lv_arc_set_value(g_ov_ring, 1000);

    build_ov_print();
    build_ov_cancel();
    build_ov_temp_dial();
    build_ov_reboot();
    build_ov_info();

    retheme_all();
    show_overlay(Overlay::None);
}

void ui_menu_set_action_callback(UiActionCallback cb) {
    g_action_cb = cb;
}

void ui_menu_set_config_callback(UiConfigChangedCallback cb) {
    g_cfg_cb = cb;
}

void ui_menu_apply_config(const DeviceConfig &cfg) {
    g_cfg_cache = cfg;
    compute_palette(cfg);
    retheme_all();
}

void ui_menu_show_page(uint8_t page, const TelemetryState &state, const DeviceConfig &cfg) {
    g_active_page = page;
    g_state_cache = state;
    g_cfg_cache = cfg;

    const bool show = (page >= 1 && page <= 4);
    set_hidden(g_pages_root, !show);
    if (!show) return;

    set_hidden(g_p1_layer, page != 1);
    set_hidden(g_p2_layer, page != 2);
    set_hidden(g_p3_layer, page != 3);
    set_hidden(g_p4_layer, page != 4);

    if (page == 1) refresh_p1_temps();
    else if (page == 2) refresh_p2_extrude();
    else if (page == 3) refresh_p3_move();
    else if (page == 4) refresh_p4_settings();
}

bool ui_menu_has_overlay() {
    return g_overlay != Overlay::None;
}

void ui_menu_open_print_overlay(const TelemetryState &state, const DeviceConfig &cfg) {
    g_state_cache = state;
    g_cfg_cache = cfg;
    g_temp_return_print = false;
    show_overlay(Overlay::PrintControl);
}

bool ui_menu_close_overlay() {
    if (g_overlay == Overlay::None) return false;
    if (g_overlay == Overlay::ConfirmCancel) {
        show_overlay(Overlay::PrintControl);
    } else if (g_overlay == Overlay::TempDial && g_temp_return_print) {
        g_temp_return_print = false;
        show_overlay(Overlay::PrintControl);
    } else {
        show_overlay(Overlay::None);
    }
    return true;
}

void ui_menu_force_close_overlay() {
    show_overlay(Overlay::None);
}

void ui_menu_update(uint8_t active_page, const TelemetryState &state, const DeviceConfig &cfg, bool is_stale) {
    g_active_page = active_page;
    g_state_cache = state;
    g_cfg_cache = cfg;
    g_stale_cache = is_stale;

    if (g_overlay == Overlay::PrintControl) {
        refresh_ov_print();
    } else if (g_overlay == Overlay::TempDial) {
        refresh_ov_temp_dial();
    } else if (g_overlay == Overlay::Info) {
        refresh_ov_info(false);
    }

    if (active_page == 1) refresh_p1_temps();
    else if (active_page == 2) refresh_p2_extrude();
    else if (active_page == 3) refresh_p3_move();
}
