#include "ui_menu.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "display_rotation.h"
#include "gif_manager.h"
#include "rotation_accel.h"
#include "ui_assets.h"

namespace {

enum class Overlay : uint8_t {
    None = 0,
    PrintControl,
    ConfirmCancel,
    TempDial,
    ConfirmReboot,
    Info,
    Rotation,
};

enum class HeaterSel : uint8_t {
    Nozzle = 0,
    Bed,
    Chamber,
};

// Concept AB-1 Stealth Ring adaptive palette
bool       g_is_light      = false;
lv_color_t g_col_bg        = LV_COLOR_MAKE(0x00, 0x00, 0x00);
lv_color_t g_col_text      = LV_COLOR_MAKE(0xF8, 0xFA, 0xFC);
lv_color_t g_col_muted     = LV_COLOR_MAKE(0x94, 0xA3, 0xB8);
lv_color_t g_col_surface   = LV_COLOR_MAKE(0x16, 0x1B, 0x26);
lv_color_t g_col_border    = LV_COLOR_MAKE(0x26, 0x2E, 0x3D);
lv_color_t g_col_tick      = LV_COLOR_MAKE(0x33, 0x41, 0x55);
lv_color_t g_col_accent    = LV_COLOR_MAKE(0xFB, 0x0E, 0x2A);
lv_color_t g_col_accent_dk = LV_COLOR_MAKE(0x1E, 0x25, 0x33);
lv_color_t g_col_value     = LV_COLOR_MAKE(0xF8, 0xFA, 0xFC);
lv_color_t g_col_bed       = LV_COLOR_MAKE(0x25, 0x63, 0xEB);
lv_color_t g_col_ok        = LV_COLOR_MAKE(0x22, 0xC5, 0x5E);
lv_color_t g_col_warn      = LV_COLOR_MAKE(0xF5, 0x9E, 0x0B);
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

lv_obj_t *g_pages_root = nullptr;
lv_obj_t *g_pages_ring = nullptr;
lv_obj_t *g_ov_root    = nullptr;
lv_obj_t *g_ov_ring    = nullptr;

struct MedallionRef {
    lv_obj_t *btn;
    lv_obj_t *icon_img;
    lv_obj_t *lbl;
    uint8_t   role;   // 0=accent, 1=bed, 2=value, 3=muted, 4=ok, 5=warn, 6=err, 7=surface
    bool      solid;
};

struct PillRef {
    lv_obj_t *btn;
    lv_obj_t *lbl;
    lv_obj_t *ico;
    uint8_t   role;
    bool      subtle_border;
};

constexpr size_t MAX_MEDALLIONS = 28;
constexpr size_t MAX_PILLS      = 32;
MedallionRef g_meds[MAX_MEDALLIONS];
size_t       g_med_count = 0;
PillRef      g_pills[MAX_PILLS];
size_t       g_pill_count = 0;

// --- Shared Temp Dial widget group struct (used for Page 1 AND Modal Overlay) ---
struct TempDialUI {
    lv_obj_t         *layer;
    lv_obj_t         *arc;
    lv_obj_t         *meter;
    lv_meter_scale_t *scale;
    lv_obj_t         *tab_bg;
    lv_obj_t         *tab_noz;
    lv_obj_t         *lbl_noz;
    lv_obj_t         *tab_bed;
    lv_obj_t         *lbl_bed;
    lv_obj_t         *tab_chm;
    lv_obj_t         *lbl_chm;
    lv_obj_t         *live_lbl;
    lv_obj_t         *tgt_lbl;
    lv_obj_t         *btn_minus;
    lv_obj_t         *lbl_minus;
    lv_obj_t         *btn_plus;
    lv_obj_t         *lbl_plus;
    lv_obj_t         *pre_pla;
    lv_obj_t         *pre_pla_lbl;
    lv_obj_t         *pre_petg;
    lv_obj_t         *pre_petg_lbl;
    lv_obj_t         *pre_abs;
    lv_obj_t         *pre_abs_lbl;
    lv_obj_t         *btn_ok;
    lv_obj_t         *ico_ok;
    lv_obj_t         *btn_x;
    lv_obj_t         *ico_x;
    HeaterSel         heater;
    int16_t           pending;
    bool              dirty;
};

TempDialUI g_p1_dial;
TempDialUI g_ov_dial;
uint32_t   g_p1_dial_key = 0xFFFFFFFFU;
uint32_t   g_ov_dial_key = 0xFFFFFFFFU;
uint32_t   g_p2_ext_key  = 0xFFFFFFFFU;
uint32_t   g_p3_move_key = 0xFFFFFFFFU;
uint32_t   g_ov_prt_key  = 0xFFFFFFFFU;

// --- Carousel Page 2: AB-1 Extrude ---
lv_obj_t *g_p2_layer     = nullptr;
lv_obj_t *g_p2_arc_l     = nullptr;
lv_obj_t *g_p2_arc_r     = nullptr;
lv_obj_t *g_p2_status    = nullptr;
lv_obj_t *g_ext_pill_l   = nullptr;
lv_obj_t *g_ext_lbl_l    = nullptr;
lv_obj_t *g_ext_hero_lbl = nullptr;
lv_obj_t *g_ext_pill_r   = nullptr;
lv_obj_t *g_ext_lbl_r    = nullptr;
lv_obj_t *g_ext_ret      = nullptr;
lv_obj_t *g_ext_ext      = nullptr;
lv_obj_t *g_ext_unload   = nullptr;
lv_obj_t *g_ext_load     = nullptr;
int16_t   g_ext_dist     = 25;
int16_t   g_ext_left_val = 10;
int16_t   g_ext_right_val = 50;

// --- Carousel Page 3: AB-1 Curved Radial Move & Level ---
lv_obj_t *g_p3_layer      = nullptr;
lv_obj_t *g_sec_fill[3]   = {nullptr, nullptr, nullptr};
lv_obj_t *g_sec_bord[3]   = {nullptr, nullptr, nullptr};
lv_obj_t *g_sec_ico[3]    = {nullptr, nullptr, nullptr};
lv_obj_t *g_sec_lbl[3]    = {nullptr, nullptr, nullptr};
lv_obj_t *g_p3_hit        = nullptr;
lv_obj_t *g_p3_home       = nullptr;
int8_t    g_p3_pressed    = -1;

// --- Carousel Page 4: AB-1 Settings ---
lv_obj_t *g_p4_layer     = nullptr;
lv_obj_t *g_p4_title     = nullptr;
lv_obj_t *g_set_bl_val   = nullptr;
lv_obj_t *g_set_lbl_rot  = nullptr;
lv_obj_t *g_set_lbl_gif  = nullptr;
lv_obj_t *g_set_lbl_slp  = nullptr;
bool      g_slp_long_pressed = false;

lv_obj_t *g_rotation_layer = nullptr;
lv_obj_t *g_rotation_controls = nullptr;
lv_obj_t *g_rotation_status = nullptr;
lv_obj_t *g_rotation_value = nullptr;
lv_obj_t *g_rotation_title = nullptr;
lv_obj_t *g_rotation_exit_label = nullptr;
uint16_t g_rotation_preview = 0;
uint32_t g_rotation_started = 0;
bool g_rotation_sampling = false;
bool g_rotation_mount_prompt = false;
GravityWindow g_gravity_window;
constexpr uint32_t ROTATION_MOUNT_MS = 4000;
constexpr uint32_t ROTATION_TIMEOUT_MS = 20000;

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
    g_col_text      = g_is_light ? lv_color_hex(0x0F172A) : lv_color_hex(0xF8FAFC);
    g_col_muted     = g_is_light ? lv_color_hex(0x64748B) : lv_color_hex(0x94A3B8);
    g_col_surface   = g_is_light ? lv_color_hex(0xF1F5F9) : lv_color_hex(0x161B26);
    g_col_border    = g_is_light ? lv_color_hex(0xCBD5E1) : lv_color_hex(0x262E3D);
    g_col_tick      = g_is_light ? lv_color_hex(0xCBD5E1) : lv_color_hex(0x334155);
    g_col_accent    = (g_is_light && is_light_hex(cfg.accent_hex)) ? dim_hex(cfg.accent_hex, 0.55f) : lv_color_hex(cfg.accent_hex);
    g_col_value     = (g_is_light && is_light_hex(cfg.value_hex))  ? dim_hex(cfg.value_hex,  0.52f) : lv_color_hex(cfg.value_hex);
    g_col_bed       = (g_is_light && is_light_hex(cfg.bed_hex))    ? dim_hex(cfg.bed_hex,    0.55f) : lv_color_hex(cfg.bed_hex);
    g_col_accent_dk = g_is_light ? lv_color_hex(0xE2E8F0) : lv_color_hex(0x1E2533);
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
        case 7: return g_col_border;
        default: return g_col_border;
    }
}

void recolor_img(lv_obj_t *img, lv_color_t col, lv_opa_t opa = LV_OPA_COVER) {
    if (!img) return;
    lv_obj_set_style_img_recolor(img, col, 0);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_img_opa(img, opa, 0);
}

lv_obj_t *make_icon_img(lv_obj_t *parent, const lv_img_dsc_t *dsc, lv_color_t col, lv_align_t align, int16_t x, int16_t y) {
    lv_obj_t *img = lv_img_create(parent);
    lv_img_set_src(img, dsc);
    recolor_img(img, col);
    lv_obj_align(img, align, x, y);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    return img;
}

void meter_hide_labels_cb(lv_event_t *e) {
    lv_obj_draw_part_dsc_t *dsc = lv_event_get_draw_part_dsc(e);
    if (dsc && dsc->part == LV_PART_TICKS && dsc->text != nullptr) {
        dsc->text[0] = '\0';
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
    lv_obj_set_style_border_color(m.btn, m.solid ? col : (m.role == 7 ? g_col_border : col), 0);
    lv_obj_set_style_border_width(m.btn, m.solid ? 0 : 1, 0);
    lv_obj_set_style_bg_color(m.btn, m.solid ? g_col_text : col, LV_STATE_PRESSED);
    if (m.icon_img) recolor_img(m.icon_img, m.solid ? fg_solid : (m.role == 7 ? g_col_text : col));
    if (m.lbl)      lv_obj_set_style_text_color(m.lbl, m.solid ? fg_solid : g_col_text, 0);
}

lv_obj_t *make_icon_medallion(
    lv_obj_t *parent,
    int16_t sz,
    int16_t x,
    int16_t y,
    const lv_img_dsc_t *icon_dsc,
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
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);

    lv_obj_t *ico = nullptr;
    if (icon_dsc) {
        ico = make_icon_img(b, icon_dsc, g_col_text, LV_ALIGN_CENTER, 0, (label_txt && label_txt[0]) ? -9 : 0);
    }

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
    bool register_ref = true,
    bool subtle_border = true
) {
    const lv_color_t col = subtle_border ? g_col_border : role_color(role);
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, g_col_surface, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, col, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, role_color(role), LV_STATE_PRESSED);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);

    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, g_col_text, 0);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    if (out_lbl) *out_lbl = l;
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    if (register_ref && g_pill_count < MAX_PILLS) g_pills[g_pill_count++] = {b, l, nullptr, role, subtle_border};
    return b;
}

void style_active_tab(lv_obj_t *btn, lv_obj_t *lbl, bool active, lv_color_t active_col) {
    if (!btn) return;
    if (active) {
        lv_obj_set_style_bg_color(btn, active_col, 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, contrast_on_fill(active_col), 0);
    } else {
        lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, g_col_muted, 0);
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

// --- Shared AB-1 Full-Face Circular Temp Dial Builder & Refresh ---

void refresh_temp_dial(TempDialUI &d, bool force = true) {
    if (!d.tgt_lbl) return;
    if (!d.dirty) {
        d.pending = heater_live_target(d.heater);
    }

    const bool has_chm = (g_state_cache.caps & KNOMI_CAP_CHAMBER_HEATER) != 0;
    const int cur_t = static_cast<int>(lroundf(heater_current_temp(d.heater)));
    const uint32_t key =
        (static_cast<uint32_t>(d.heater) & 0x3U) |
        ((static_cast<uint32_t>(d.pending) & 0x3FFU) << 2) |
        ((d.dirty ? 1U : 0U) << 12) |
        ((has_chm ? 1U : 0U) << 13) |
        ((static_cast<uint32_t>(cur_t) & 0x3FFU) << 14) |
        ((static_cast<uint32_t>(g_state_cache.caps) & 0xFFU) << 24);
    uint32_t &last_key = (&d == &g_ov_dial) ? (g_ov_dial_key) : (g_p1_dial_key);
    if (!force && last_key == key) return;
    last_key = key;

    set_hidden(d.tab_chm, !has_chm);
    if (has_chm) {
        lv_obj_set_size(d.tab_bg, 114, 22);
        lv_obj_set_size(d.tab_noz, 36, 18);
        lv_obj_set_size(d.tab_bed, 36, 18);
        lv_obj_set_size(d.tab_chm, 36, 18);
        lv_obj_align(d.tab_noz, LV_ALIGN_CENTER, -37, 0);
        lv_obj_align(d.tab_bed, LV_ALIGN_CENTER,   0, 0);
        lv_obj_align(d.tab_chm, LV_ALIGN_CENTER,  37, 0);
    } else {
        lv_obj_set_size(d.tab_bg, 84, 22);
        lv_obj_set_size(d.tab_noz, 40, 18);
        lv_obj_set_size(d.tab_bed, 40, 18);
        lv_obj_align(d.tab_noz, LV_ALIGN_CENTER, -20, 0);
        lv_obj_align(d.tab_bed, LV_ALIGN_CENTER,  20, 0);
    }
    if (!has_chm && d.heater == HeaterSel::Chamber) {
        d.heater = HeaterSel::Nozzle;
        d.dirty = false;
        d.pending = heater_live_target(d.heater);
    }

    lv_obj_set_style_bg_color(d.tab_bg, g_col_surface, 0);
    lv_obj_set_style_border_color(d.tab_bg, g_col_border, 0);
    style_active_tab(d.tab_noz, d.lbl_noz, d.heater == HeaterSel::Nozzle,  g_col_accent);
    style_active_tab(d.tab_bed, d.lbl_bed, d.heater == HeaterSel::Bed,     g_col_bed);
    style_active_tab(d.tab_chm, d.lbl_chm, d.heater == HeaterSel::Chamber, g_col_warn);

    const lv_color_t hcol = (d.heater == HeaterSel::Bed) ? g_col_bed
        : ((d.heater == HeaterSel::Chamber) ? g_col_warn : g_col_accent);
    const int16_t max_t = heater_max_temp(d.heater);
    const int32_t arc_v = (max_t > 0) ? static_cast<int32_t>((static_cast<int32_t>(d.pending) * 1000L) / max_t) : 0;
    lv_obj_set_style_arc_color(d.arc, g_col_accent_dk, LV_PART_MAIN);
    lv_obj_set_style_arc_color(d.arc, hcol, LV_PART_INDICATOR);
    lv_arc_set_value(d.arc, arc_v);

    char buf[32];
    snprintf(buf, sizeof(buf), "NOW %.0f\xC2\xB0", heater_current_temp(d.heater));
    lv_label_set_text(d.live_lbl, buf);
    lv_obj_set_style_text_color(d.live_lbl, g_col_muted, 0);

    if (d.pending > 0) snprintf(buf, sizeof(buf), "%d\xC2\xB0", static_cast<int>(d.pending));
    else snprintf(buf, sizeof(buf), "OFF");
    lv_label_set_text(d.tgt_lbl, buf);
    lv_obj_set_style_text_color(d.tgt_lbl, d.dirty ? hcol : g_col_text, 0);

    lv_obj_set_style_bg_color(d.btn_minus, g_col_surface, 0);
    lv_obj_set_style_border_color(d.btn_minus, g_col_border, 0);
    lv_obj_set_style_text_color(d.lbl_minus, g_col_text, 0);
    lv_obj_set_style_bg_color(d.btn_plus, g_col_surface, 0);
    lv_obj_set_style_border_color(d.btn_plus, g_col_border, 0);
    lv_obj_set_style_text_color(d.lbl_plus, g_col_text, 0);

    const uint16_t pla_t  = (d.heater == HeaterSel::Bed) ? g_cfg_cache.pla_bed  : g_cfg_cache.pla_noz;
    const uint16_t petg_t = (d.heater == HeaterSel::Bed) ? g_cfg_cache.petg_bed : g_cfg_cache.petg_noz;
    const uint16_t abs_t  = (d.heater == HeaterSel::Bed) ? g_cfg_cache.abs_bed  : g_cfg_cache.abs_noz;
    auto style_pre = [&](lv_obj_t *b, lv_obj_t *l, uint16_t t) {
        const bool match = (d.heater != HeaterSel::Chamber) && (d.pending == static_cast<int16_t>(t));
        lv_obj_set_style_bg_color(b, g_col_surface, 0);
        lv_obj_set_style_border_color(b, match ? hcol : g_col_border, 0);
        lv_obj_set_style_text_color(l, match ? g_col_text : g_col_muted, 0);
    };
    style_pre(d.pre_pla,  d.pre_pla_lbl,  pla_t);
    style_pre(d.pre_petg, d.pre_petg_lbl, petg_t);
    style_pre(d.pre_abs,  d.pre_abs_lbl,  abs_t);

    lv_obj_set_style_bg_color(d.btn_ok, hcol, 0);
    recolor_img(d.ico_ok, contrast_on_fill(hcol));
    lv_obj_set_style_bg_color(d.btn_x, g_col_surface, 0);
    lv_obj_set_style_border_color(d.btn_x, g_col_border, 0);
    recolor_img(d.ico_x, g_col_text);
}

void on_dial_tab(lv_event_t *e) {
    if (!btn_debounce()) return;
    TempDialUI *d = static_cast<TempDialUI *>(lv_event_get_user_data(e));
    lv_obj_t *t = lv_event_get_target(e);
    if (t == d->tab_noz) d->heater = HeaterSel::Nozzle;
    else if (t == d->tab_bed) d->heater = HeaterSel::Bed;
    else if (t == d->tab_chm) d->heater = HeaterSel::Chamber;
    d->dirty = false;
    d->pending = heater_live_target(d->heater);
    refresh_temp_dial(*d);
}

void on_dial_step(lv_event_t *e) {
    const lv_event_code_t code = lv_event_get_code(e);
    TempDialUI *d = static_cast<TempDialUI *>(lv_event_get_user_data(e));
    const int sign = (lv_event_get_target(e) == d->btn_plus) ? 1 : -1;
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
    int32_t next = static_cast<int32_t>(d->pending) + step;
    const int32_t hi = heater_max_temp(d->heater);
    if (next < 0) next = 0;
    if (next > hi) next = hi;
    d->pending = static_cast<int16_t>(next);
    d->dirty = true;
    refresh_temp_dial(*d);
}

void on_dial_preset(lv_event_t *e) {
    if (!btn_debounce()) return;
    TempDialUI *d = static_cast<TempDialUI *>(lv_event_get_user_data(e));
    lv_obj_t *t = lv_event_get_target(e);
    uint16_t noz = g_cfg_cache.pla_noz, bed = g_cfg_cache.pla_bed;
    if (t == d->pre_petg) { noz = g_cfg_cache.petg_noz; bed = g_cfg_cache.petg_bed; }
    else if (t == d->pre_abs) { noz = g_cfg_cache.abs_noz; bed = g_cfg_cache.abs_bed; }
    d->pending = (d->heater == HeaterSel::Bed) ? static_cast<int16_t>(bed) : static_cast<int16_t>(noz);
    d->dirty = false;
    refresh_temp_dial(*d);
    char extra[64];
    snprintf(extra, sizeof(extra), "\"nozzle\":%u,\"bed\":%u", static_cast<unsigned>(noz), static_cast<unsigned>(bed));
    emit_action("preheat", extra);
}

void on_dial_ok(lv_event_t *e) {
    if (!btn_debounce()) return;
    TempDialUI *d = static_cast<TempDialUI *>(lv_event_get_user_data(e));
    const char *hname = (d->heater == HeaterSel::Bed) ? "heater_bed" : ((d->heater == HeaterSel::Chamber) ? "chamber" : "extruder");
    char extra[64];
    snprintf(extra, sizeof(extra), "\"heater\":\"%s\",\"target\":%d", hname, static_cast<int>(d->pending));
    d->dirty = false;
    refresh_temp_dial(*d);
    emit_action("set_temp", extra);
}

void on_dial_x(lv_event_t *e) {
    if (!btn_debounce()) return;
    TempDialUI *d = static_cast<TempDialUI *>(lv_event_get_user_data(e));
    if (d == &g_ov_dial) {
        ui_menu_close_overlay();
        return;
    }
    // On Page 1: X turns active heater OFF immediately
    d->pending = 0;
    d->dirty = false;
    refresh_temp_dial(*d);
    const char *hname = (d->heater == HeaterSel::Bed) ? "heater_bed" : ((d->heater == HeaterSel::Chamber) ? "chamber" : "extruder");
    char extra[64];
    snprintf(extra, sizeof(extra), "\"heater\":\"%s\",\"target\":0", hname);
    emit_action("set_temp", extra);
}

void build_temp_dial(lv_obj_t *parent, TempDialUI &d) {
    d.layer = make_sublayer(parent);
    d.heater = HeaterSel::Nozzle;
    d.pending = 0;
    d.dirty = false;
    d.meter = nullptr;
    d.scale = nullptr;

    // Clean 7px 270° arc without interior ticks (+20px breathing room)
    d.arc = make_ring_arc(d.layer, 216, 7, 135, 270);

    // Segmented top pill: NOZ | BED | CHM
    d.tab_bg = lv_obj_create(d.layer);
    lv_obj_set_size(d.tab_bg, 114, 22);
    lv_obj_align(d.tab_bg, LV_ALIGN_CENTER, 0, -58);
    lv_obj_set_style_radius(d.tab_bg, 11, 0);
    lv_obj_set_style_border_width(d.tab_bg, 1, 0);
    lv_obj_set_style_pad_all(d.tab_bg, 0, 0);
    lv_obj_clear_flag(d.tab_bg, LV_OBJ_FLAG_SCROLLABLE);

    auto make_tab = [&](const char *txt, int16_t x, lv_obj_t **out_lbl) -> lv_obj_t * {
        lv_obj_t *b = lv_btn_create(d.tab_bg);
        lv_obj_set_size(b, 36, 18);
        lv_obj_align(b, LV_ALIGN_CENTER, x, 0);
        lv_obj_set_style_radius(b, 9, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_t *l = make_lbl(b, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, 0, txt);
        *out_lbl = l;
        lv_obj_add_event_cb(b, on_dial_tab, LV_EVENT_CLICKED, &d);
        return b;
    };
    d.tab_noz = make_tab("NOZ", -37, &d.lbl_noz);
    d.tab_bed = make_tab("BED",   0, &d.lbl_bed);
    d.tab_chm = make_tab("CHM",  37, &d.lbl_chm);

    d.live_lbl = make_lbl(d.layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -36, "NOW --");
    d.tgt_lbl  = make_lbl(d.layer, &lv_font_montserrat_28, g_col_text,  LV_ALIGN_CENTER, 0,  -8, "OFF");

    auto make_step = [&](const char *sym, int16_t x, lv_obj_t **out_lbl) -> lv_obj_t * {
        lv_obj_t *b = lv_btn_create(d.layer);
        lv_obj_set_size(b, 36, 36);
        lv_obj_align(b, LV_ALIGN_CENTER, x, -8);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        *out_lbl = make_lbl(b, &lv_font_montserrat_20, g_col_text, LV_ALIGN_CENTER, 0, 0, sym);
        lv_obj_add_event_cb(b, on_dial_step, LV_EVENT_CLICKED, &d);
        lv_obj_add_event_cb(b, on_dial_step, LV_EVENT_LONG_PRESSED_REPEAT, &d);
        return b;
    };
    d.btn_minus = make_step("-", -64, &d.lbl_minus);
    d.btn_plus  = make_step("+",             64, &d.lbl_plus);

    auto make_pre = [&](const char *txt, int16_t x, lv_obj_t **out_lbl) -> lv_obj_t * {
        lv_obj_t *b = lv_btn_create(d.layer);
        lv_obj_set_size(b, 42, 24);
        lv_obj_align(b, LV_ALIGN_CENTER, x, 26);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        *out_lbl = make_lbl(b, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, 0, txt);
        lv_obj_add_event_cb(b, on_dial_preset, LV_EVENT_CLICKED, &d);
        return b;
    };
    d.pre_pla  = make_pre("PLA",  -46, &d.pre_pla_lbl);
    d.pre_petg = make_pre("PETG",   0, &d.pre_petg_lbl);
    d.pre_abs  = make_pre("ABS",   46, &d.pre_abs_lbl);

    // Bottom check / cross circles
    d.btn_ok = lv_btn_create(d.layer);
    lv_obj_set_size(d.btn_ok, 36, 36);
    lv_obj_align(d.btn_ok, LV_ALIGN_CENTER, -24, 62);
    lv_obj_set_style_radius(d.btn_ok, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(d.btn_ok, 0, 0);
    lv_obj_set_style_shadow_width(d.btn_ok, 0, 0);
    lv_obj_set_style_pad_all(d.btn_ok, 0, 0);
    d.ico_ok = make_icon_img(d.btn_ok, &ui_ico_check_20, lv_color_hex(0xFFFFFF), LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(d.btn_ok, on_dial_ok, LV_EVENT_CLICKED, &d);

    d.btn_x = lv_btn_create(d.layer);
    lv_obj_set_size(d.btn_x, 36, 36);
    lv_obj_align(d.btn_x, LV_ALIGN_CENTER, 24, 62);
    lv_obj_set_style_radius(d.btn_x, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(d.btn_x, 1, 0);
    lv_obj_set_style_shadow_width(d.btn_x, 0, 0);
    lv_obj_set_style_pad_all(d.btn_x, 0, 0);
    d.ico_x = make_icon_img(d.btn_x, &ui_ico_cross_20, g_col_text, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(d.btn_x, on_dial_x, LV_EVENT_CLICKED, &d);
}

// --- Dynamic Refresh Helpers ---

void refresh_p2_extrude(bool force = true) {
    const int noz_t = static_cast<int>(lroundf(g_state_cache.nozzle_temp));
    const uint32_t key =
        (static_cast<uint32_t>(g_ext_dist) & 0x7FU) |
        ((static_cast<uint32_t>(noz_t) & 0x3FFU) << 7) |
        ((static_cast<uint32_t>(g_state_cache.caps) & 0xFFU) << 17) |
        ((g_stale_cache ? 1U : 0U) << 25);
    if (!force && g_p2_ext_key == key) return;
    g_p2_ext_key = key;

    if (g_ext_dist == 10)      { g_ext_left_val = 25; g_ext_right_val = 50; }
    else if (g_ext_dist == 50) { g_ext_left_val = 10; g_ext_right_val = 25; }
    else                       { g_ext_left_val = 10; g_ext_right_val = 50; }

    char buf[16];
    if (g_ext_lbl_l) { snprintf(buf, sizeof(buf), "%d", static_cast<int>(g_ext_left_val));  lv_label_set_text(g_ext_lbl_l, buf); }
    if (g_ext_lbl_r) { snprintf(buf, sizeof(buf), "%d", static_cast<int>(g_ext_right_val)); lv_label_set_text(g_ext_lbl_r, buf); }
    if (g_ext_hero_lbl) {
        snprintf(buf, sizeof(buf), "%dmm", static_cast<int>(g_ext_dist));
        lv_label_set_text(g_ext_hero_lbl, buf);
        lv_obj_set_style_text_color(g_ext_hero_lbl, g_col_text, 0);
    }

    const bool can_ext = (g_state_cache.caps & KNOMI_CAP_CAN_EXTRUDE) != 0;
    const bool ctrl_ok = (g_state_cache.caps & KNOMI_CAP_CONTROL_ENABLED) != 0;
    const bool allow_ext = can_ext && ctrl_ok && !g_stale_cache;
    if (g_ext_ret) { if (allow_ext) lv_obj_clear_state(g_ext_ret, LV_STATE_DISABLED); else lv_obj_add_state(g_ext_ret, LV_STATE_DISABLED); }
    if (g_ext_ext) { if (allow_ext) lv_obj_clear_state(g_ext_ext, LV_STATE_DISABLED); else lv_obj_add_state(g_ext_ext, LV_STATE_DISABLED); }

    if (g_p2_status) {
        if (!ctrl_ok) {
            lv_label_set_text(g_p2_status, "READ-ONLY");
            lv_obj_set_style_text_color(g_p2_status, g_col_warn, 0);
            set_hidden(g_p2_status, false);
        } else if (!can_ext) {
            snprintf(buf, sizeof(buf), "COLD %.0f\xC2\xB0", g_state_cache.nozzle_temp);
            lv_label_set_text(g_p2_status, buf);
            lv_obj_set_style_text_color(g_p2_status, g_col_warn, 0);
            set_hidden(g_p2_status, false);
        } else {
            set_hidden(g_p2_status, true);
        }
    }

    if (g_p2_arc_l) lv_obj_set_style_arc_color(g_p2_arc_l, g_col_bed, LV_PART_INDICATOR);
    if (g_p2_arc_r) lv_obj_set_style_arc_color(g_p2_arc_r, g_col_accent, LV_PART_INDICATOR);

    set_hidden(g_ext_unload, (g_state_cache.caps & KNOMI_CAP_UNLOAD_MACRO) == 0);
    set_hidden(g_ext_load,   (g_state_cache.caps & KNOMI_CAP_LOAD_MACRO) == 0);
}

void refresh_p3_move(bool force = true) {
    const uint32_t key =
        (static_cast<uint32_t>(g_state_cache.caps) & 0xFFFFU) |
        ((static_cast<uint32_t>(g_p3_pressed + 2) & 0xFU) << 16);
    if (!force && g_p3_move_key == key) return;
    g_p3_move_key = key;

    const bool has_qgl   = (g_state_cache.caps & KNOMI_CAP_QGL) != 0;
    const bool has_ztilt = (g_state_cache.caps & KNOMI_CAP_ZTILT) != 0;
    const bool has_mesh  = (g_state_cache.caps & KNOMI_CAP_BED_MESH) != 0;
    const bool lvl_ok    = has_qgl || has_ztilt;

    if (g_sec_lbl[0]) {
        lv_label_set_text(g_sec_lbl[0], has_qgl ? "QGL" : (has_ztilt ? "Z-TILT" : "LEVEL"));
        lv_obj_set_style_text_color(g_sec_lbl[0], lvl_ok ? g_col_text : g_col_muted, 0);
        lv_obj_set_style_text_opa(g_sec_lbl[0], lvl_ok ? LV_OPA_COVER : LV_OPA_50, 0);
    }
    if (g_sec_ico[0]) recolor_img(g_sec_ico[0], lvl_ok ? g_col_bed : g_col_muted, lvl_ok ? LV_OPA_COVER : LV_OPA_40);

    if (g_sec_lbl[1]) {
        lv_obj_set_style_text_color(g_sec_lbl[1], has_mesh ? g_col_text : g_col_muted, 0);
        lv_obj_set_style_text_opa(g_sec_lbl[1], has_mesh ? LV_OPA_COVER : LV_OPA_50, 0);
    }
    if (g_sec_ico[1]) recolor_img(g_sec_ico[1], has_mesh ? g_col_text : g_col_muted, has_mesh ? LV_OPA_COVER : LV_OPA_40);

    if (g_sec_lbl[2]) lv_obj_set_style_text_color(g_sec_lbl[2], g_col_text, 0);
    if (g_sec_ico[2]) recolor_img(g_sec_ico[2], g_col_muted);

    for (int i = 0; i < 3; ++i) {
        const bool hi = (g_p3_pressed == i);
        recolor_img(g_sec_fill[i], hi ? g_col_border : g_col_surface);
        recolor_img(g_sec_bord[i], hi ? g_col_accent : g_col_border);
    }
}

void refresh_p4_settings() {
    const DeviceConfig &c = g_cfg_ptr ? *g_cfg_ptr : g_cfg_cache;
    char buf[28];
    if (g_set_bl_val) {
        snprintf(buf, sizeof(buf), "BL %u", static_cast<unsigned>(c.brightness));
        lv_label_set_text(g_set_bl_val, buf);
        lv_obj_set_style_text_color(g_set_bl_val, g_col_text, 0);
    }
    if (g_set_lbl_rot) {
        snprintf(buf, sizeof(buf), "ROT %u\xC2\xB0", static_cast<unsigned>(c.rotation_deg));
        lv_label_set_text(g_set_lbl_rot, buf);
    }
    if (g_set_lbl_gif) lv_label_set_text(g_set_lbl_gif, c.use_gifs ? "GIF ON" : "GIF OFF");
    if (g_set_lbl_slp) {
        const bool dim_mode = (c.sleep_brightness > 0);
        if (c.sleep_min == 0) snprintf(buf, sizeof(buf), dim_mode ? "DIM OFF" : "SLP OFF");
        else snprintf(buf, sizeof(buf), dim_mode ? "DIM %um" : "SLP %um", static_cast<unsigned>(c.sleep_min));
        lv_label_set_text(g_set_lbl_slp, buf);
    }
}

void refresh_ov_print(bool force = true) {
    const bool paused = (strcmp(g_state_cache.print_state, "paused") == 0);
    const int pct = static_cast<int>(lroundf(g_state_cache.progress * 100.0f));
    const uint32_t rem_m = g_state_cache.remaining_sec / 60U;
    const uint32_t el_m  = g_state_cache.elapsed_sec / 60U;
    const int noz_t = static_cast<int>(lroundf(g_state_cache.nozzle_temp));
    const uint32_t key =
        (paused ? 1U : 0U) |
        ((static_cast<uint32_t>(pct) & 0x7FU) << 1) |
        ((rem_m & 0x3FFU) << 8) |
        ((el_m & 0xFFU) << 18) |
        ((static_cast<uint32_t>(noz_t) & 0x3FU) << 26);
    if (!force && g_ov_prt_key == key) return;
    g_ov_prt_key = key;

    if (g_ov_prt_arc) {
        lv_obj_set_style_arc_color(g_ov_prt_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_ov_prt_arc, paused ? g_col_warn : g_col_accent, LV_PART_INDICATOR);
        lv_arc_set_value(g_ov_prt_arc, static_cast<int32_t>(lroundf(g_state_cache.progress * 1000.0f)));
    }
    if (g_ov_prt_title) {
        lv_label_set_text(g_ov_prt_title, paused ? "PAUSED" : "PRINTING");
        lv_obj_set_style_text_color(g_ov_prt_title, paused ? g_col_warn : g_col_text, 0);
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
        lv_img_set_src(g_ov_prt_ico_pause, paused ? &ui_ico_play_24 : &ui_ico_pause_24);
        recolor_img(g_ov_prt_ico_pause, fg);
    }
    if (g_ov_prt_lbl_pause) {
        lv_label_set_text(g_ov_prt_lbl_pause, paused ? "RESUME" : "PAUSE");
        lv_obj_set_style_text_color(g_ov_prt_lbl_pause, fg, 0);
    }
}

void refresh_ov_info(bool refresh_fs) {
    char buf[40];
    if (g_ov_info_fw) {
        lv_label_set_text(g_ov_info_fw, "FW v" KNOMI_FW_VERSION);
        lv_obj_set_style_text_color(g_ov_info_fw, g_col_accent, 0);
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
    if (g_overlay == Overlay::Rotation && g_rotation_sampling && ov != Overlay::Rotation) {
        rotation_accel_stop();
        g_rotation_sampling = false;
    }
    g_overlay = ov;
    const bool open = (ov != Overlay::None);
    set_hidden(g_ov_root, !open);
    if (!open) return;

    lv_obj_move_foreground(g_ov_root);
    set_hidden(g_ov_ring, (ov == Overlay::PrintControl || ov == Overlay::TempDial));
    set_hidden(g_ov_prt_layer,    ov != Overlay::PrintControl);
    set_hidden(g_ov_cancel_layer, ov != Overlay::ConfirmCancel);
    set_hidden(g_ov_dial.layer,   ov != Overlay::TempDial);
    set_hidden(g_ov_reboot_layer, ov != Overlay::ConfirmReboot);
    set_hidden(g_ov_info_layer,   ov != Overlay::Info);
    set_hidden(g_rotation_layer, ov != Overlay::Rotation);

    if (ov == Overlay::PrintControl) refresh_ov_print();
    else if (ov == Overlay::TempDial) refresh_temp_dial(g_ov_dial);
    else if (ov == Overlay::Info) refresh_ov_info(true);
}

void open_temp_dial(HeaterSel sel, bool return_to_print) {
    g_ov_dial.heater = sel;
    g_ov_dial.dirty = false;
    g_ov_dial.pending = heater_live_target(sel);
    g_temp_return_print = return_to_print;
    show_overlay(Overlay::TempDial);
}

// --- Event Handlers ---

void on_simple_action(lv_event_t *e) {
    if (!btn_debounce()) return;
    const char *act = static_cast<const char *>(lv_event_get_user_data(e));
    if (act) emit_action(act);
}

void on_ext_pick_side(lv_event_t *e) {
    if (!btn_debounce()) return;
    const bool is_left = (lv_event_get_target(e) == g_ext_pill_l);
    g_ext_dist = is_left ? g_ext_left_val : g_ext_right_val;
    refresh_p2_extrude();
}

void on_ext_move(lv_event_t *e) {
    if (!btn_debounce()) return;
    const int dist = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)) * g_ext_dist);
    char extra[64];
    snprintf(extra, sizeof(extra), "\"dist\":%d,\"speed\":300", dist);
    emit_action("extrude", extra);
}

int8_t hit_sector(const lv_point_t &pt) {
    const float dx = static_cast<float>(pt.x) - 120.0f;
    const float dy = static_cast<float>(pt.y) - 120.0f;
    const float r = sqrtf(dx * dx + dy * dy);
    if (r < 40.0f || r > 104.0f) return -1;
    float ang = atan2f(dy, dx) * 57.2957795f;
    if (ang < 0.0f) ang += 360.0f;
    if (ang >= 30.0f && ang < 150.0f) return 2;   // Bottom: OFF
    if (ang >= 150.0f && ang < 270.0f) return 0;  // Top-Left: Z-TILT/QGL
    return 1;                                      // Top-Right: MESH
}

void on_p3_sector_event(lv_event_t *e) {
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_indev_get_act();
        if (!indev) return;
        lv_point_t pt;
        lv_indev_get_point(indev, &pt);
        g_p3_pressed = hit_sector(pt);
        refresh_p3_move();
    } else if (code == LV_EVENT_PRESS_LOST) {
        g_p3_pressed = -1;
        refresh_p3_move();
    } else if (code == LV_EVENT_RELEASED) {
        const int8_t sec = g_p3_pressed;
        g_p3_pressed = -1;
        refresh_p3_move();
        (void)sec;
    } else if (code == LV_EVENT_CLICKED) {
        lv_indev_t *indev = lv_indev_get_act();
        if (!indev) return;
        lv_point_t pt;
        lv_indev_get_point(indev, &pt);
        const int8_t sec = hit_sector(pt);
        g_p3_pressed = -1;
        refresh_p3_move();
        if (sec < 0 || !btn_debounce()) return;
        if (sec == 0) {
            if ((g_state_cache.caps & (KNOMI_CAP_QGL | KNOMI_CAP_ZTILT)) != 0) emit_action("level");
        } else if (sec == 1) {
            if ((g_state_cache.caps & KNOMI_CAP_BED_MESH) != 0) emit_action("bed_mesh");
        } else if (sec == 2) {
            emit_action("motors_off");
        }
    }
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
    const int degrees = g_cfg_ptr->rotation_deg;
    g_cfg_ptr->rotation_deg = normalize_rotation((degrees / 45 + 1) * 45);
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void refresh_rotation_value() {
    char text[12];
    snprintf(text, sizeof(text), "%u\xC2\xB0", static_cast<unsigned>(g_rotation_preview));
    lv_label_set_text(g_rotation_value, text);
}

void finish_auto_rotation(const char *status) {
    if (g_rotation_sampling) rotation_accel_stop();
    g_rotation_sampling = false;
    lv_label_set_text(g_rotation_status, status);
    lv_label_set_text(g_rotation_exit_label, "CANCEL");
    refresh_rotation_value();
    set_hidden(g_rotation_controls, false);
}

void on_set_rot_long(lv_event_t *) {
    if (!g_cfg_ptr) return;
    g_rotation_preview = g_cfg_ptr->rotation_deg;
    g_gravity_window = {};
    g_rotation_sampling = rotation_accel_start();
    g_rotation_started = millis();
    show_overlay(Overlay::Rotation);
    set_hidden(g_rotation_controls, true);
    if (g_rotation_sampling) {
        g_rotation_mount_prompt = true;
        lv_label_set_text(g_rotation_status, "Place in mount\nthen hold still");
        lv_label_set_text(g_rotation_exit_label, "MANUAL");
    } else {
        finish_auto_rotation("Sensor unavailable");
    }
}

void update_auto_rotation() {
    const uint32_t elapsed = millis() - g_rotation_started;
    if (elapsed < ROTATION_MOUNT_MS) return;
    if (elapsed >= ROTATION_TIMEOUT_MS) {
        finish_auto_rotation("Couldn't get a still reading");
        return;
    }

    if (g_rotation_mount_prompt) {
        g_rotation_mount_prompt = false;
        lv_label_set_text(g_rotation_status, "Hold still...");
    }
    Acceleration sample;
    if (!rotation_accel_read(sample)) return;
    switch (g_gravity_window.add(sample, g_rotation_preview)) {
        case GravityResult::Ready:   finish_auto_rotation("Check alignment"); break;
        case GravityResult::TooFlat: finish_auto_rotation("Too flat for auto"); break;
        case GravityResult::Waiting: break;
    }
}

void on_rotation_step(lv_event_t *e) {
    const int step = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
    g_rotation_preview = normalize_rotation(g_rotation_preview + step);
    refresh_rotation_value();
}

void on_rotation_manual(lv_event_t *) {
    if (g_rotation_sampling) finish_auto_rotation("Adjust angle");
    else show_overlay(Overlay::None);
}

void on_rotation_save(lv_event_t *) {
    const bool changed = g_cfg_ptr->rotation_deg != g_rotation_preview;
    g_cfg_ptr->rotation_deg = g_rotation_preview;
    show_overlay(Overlay::None);
    if (changed) notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_set_gif(lv_event_t *) {
    if (!btn_debounce() || !g_cfg_ptr) return;
    g_cfg_ptr->use_gifs = !g_cfg_ptr->use_gifs;
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_set_sleep(lv_event_t *) {
    if (g_slp_long_pressed) {
        g_slp_long_pressed = false;
        return;
    }
    if (!btn_debounce() || !g_cfg_ptr) return;
    const uint8_t cur = g_cfg_ptr->sleep_min;
    if (cur == 0) g_cfg_ptr->sleep_min = 5;
    else if (cur <= 5) g_cfg_ptr->sleep_min = 10;
    else if (cur <= 10) g_cfg_ptr->sleep_min = 30;
    else g_cfg_ptr->sleep_min = 0;
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_set_sleep_long(lv_event_t *) {
    if (!g_cfg_ptr) return;
    g_slp_long_pressed = true;
    g_cfg_ptr->sleep_brightness = (g_cfg_ptr->sleep_brightness == 0) ? 2 : 0;
    notify_cfg_changed(false);
    refresh_p4_settings();
}

void on_open_info(lv_event_t *) { if (btn_debounce()) show_overlay(Overlay::Info); }
void on_ask_reboot(lv_event_t *) { if (btn_debounce()) show_overlay(Overlay::ConfirmReboot); }
void on_reboot_yes(lv_event_t *) { if (!btn_debounce()) return; show_overlay(Overlay::None); notify_cfg_changed(true); }
void on_ov_close(lv_event_t *) { if (btn_debounce()) ui_menu_close_overlay(); }
void on_prt_pause_toggle(lv_event_t *) {
    if (!btn_debounce()) return;
    emit_action((strcmp(g_state_cache.print_state, "paused") == 0) ? "resume" : "pause");
}
void on_prt_temp(lv_event_t *) { if (btn_debounce()) open_temp_dial(HeaterSel::Nozzle, true); }
void on_prt_ask_cancel(lv_event_t *) { if (btn_debounce()) show_overlay(Overlay::ConfirmCancel); }
void on_cancel_keep(lv_event_t *) { if (btn_debounce()) show_overlay(Overlay::PrintControl); }
void on_cancel_stop(lv_event_t *) { if (!btn_debounce()) return; emit_action("cancel"); show_overlay(Overlay::None); }

// --- Build AB-1 Carousel Pages & Overlays ---

void build_page2_extrude() {
    g_p2_layer = make_sublayer(g_pages_root);

    // Dual top accent arc matching AB-1 Screen #4 (blue left, red right)
    g_p2_arc_l = lv_arc_create(g_p2_layer);
    lv_obj_set_size(g_p2_arc_l, 214, 214);
    lv_obj_center(g_p2_arc_l);
    lv_arc_set_rotation(g_p2_arc_l, 212);
    lv_arc_set_bg_angles(g_p2_arc_l, 0, 56);
    lv_arc_set_range(g_p2_arc_l, 0, 100);
    lv_arc_set_value(g_p2_arc_l, 100);
    lv_obj_remove_style(g_p2_arc_l, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(g_p2_arc_l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(g_p2_arc_l, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_p2_arc_l, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(g_p2_arc_l, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(g_p2_arc_l, true, LV_PART_INDICATOR);

    g_p2_arc_r = lv_arc_create(g_p2_layer);
    lv_obj_set_size(g_p2_arc_r, 214, 214);
    lv_obj_center(g_p2_arc_r);
    lv_arc_set_rotation(g_p2_arc_r, 272);
    lv_arc_set_bg_angles(g_p2_arc_r, 0, 56);
    lv_arc_set_range(g_p2_arc_r, 0, 100);
    lv_arc_set_value(g_p2_arc_r, 100);
    lv_obj_remove_style(g_p2_arc_r, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(g_p2_arc_r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(g_p2_arc_r, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_p2_arc_r, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(g_p2_arc_r, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(g_p2_arc_r, true, LV_PART_INDICATOR);

    g_p2_status = make_lbl(g_p2_layer, &lv_font_montserrat_12, g_col_warn, LV_ALIGN_CENTER, 0, -72, "COLD");
    set_hidden(g_p2_status, true);

    g_ext_pill_l   = make_pill(g_p2_layer, 34, 24, -60, -44, "10", &lv_font_montserrat_12, 3, on_ext_pick_side, nullptr, &g_ext_lbl_l, true, true);
    g_ext_hero_lbl = make_lbl(g_p2_layer, &lv_font_montserrat_24, g_col_text, LV_ALIGN_CENTER, 0, -44, "25mm");
    g_ext_pill_r   = make_pill(g_p2_layer, 34, 24,  60, -44, "50", &lv_font_montserrat_12, 3, on_ext_pick_side, nullptr, &g_ext_lbl_r, true, true);

    g_ext_ret = make_icon_medallion(g_p2_layer, 64, -42, 8, &ui_ico_arrow_up_24, "RET", 1, true, on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    g_ext_ext = make_icon_medallion(g_p2_layer, 64,  42, 8, &ui_ico_arrow_dn_24, "EXT", 0, true, on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    g_ext_unload = make_pill(g_p2_layer, 54, 24, -32, 60, "UNLOAD", &lv_font_montserrat_12, 3, on_simple_action, const_cast<char *>("unload_filament"));
    g_ext_load   = make_pill(g_p2_layer, 54, 24,  32, 60, "LOAD",   &lv_font_montserrat_12, 3, on_simple_action, const_cast<char *>("load_filament"));
}

void build_page3_move() {
    g_p3_layer = make_sublayer(g_pages_root);

    const lv_img_dsc_t *fills[3] = {&ui_sec_tl_fill, &ui_sec_tr_fill, &ui_sec_bot_fill};
    const lv_img_dsc_t *bords[3] = {&ui_sec_tl_border, &ui_sec_tr_border, &ui_sec_bot_border};
    const int16_t sx[3] = {UI_SEC_TL_X, UI_SEC_TR_X, UI_SEC_BOT_X};
    const int16_t sy[3] = {UI_SEC_TL_Y, UI_SEC_TR_Y, UI_SEC_BOT_Y};
    for (int i = 0; i < 3; ++i) {
        g_sec_fill[i] = lv_img_create(g_p3_layer);
        lv_img_set_src(g_sec_fill[i], fills[i]);
        lv_obj_set_pos(g_sec_fill[i], sx[i], sy[i]);
        recolor_img(g_sec_fill[i], g_col_surface);
        lv_obj_clear_flag(g_sec_fill[i], LV_OBJ_FLAG_CLICKABLE);

        g_sec_bord[i] = lv_img_create(g_p3_layer);
        lv_img_set_src(g_sec_bord[i], bords[i]);
        lv_obj_set_pos(g_sec_bord[i], sx[i], sy[i]);
        recolor_img(g_sec_bord[i], g_col_border);
        lv_obj_clear_flag(g_sec_bord[i], LV_OBJ_FLAG_CLICKABLE);
    }

    // Sector icons + crisp labels safely inside R=43..96 curved sectors
    g_sec_ico[0] = make_icon_img(g_p3_layer, &ui_ico_ztilt_24, g_col_bed,   LV_ALIGN_CENTER, -62, -40);
    g_sec_lbl[0] = make_lbl(g_p3_layer, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, -64, -18, "Z-TILT");

    g_sec_ico[1] = make_icon_img(g_p3_layer, &ui_ico_mesh_24,  g_col_text,  LV_ALIGN_CENTER,  62, -40);
    g_sec_lbl[1] = make_lbl(g_p3_layer, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER,  64, -18, "MESH");

    g_sec_ico[2] = make_icon_img(g_p3_layer, &ui_ico_power_24, g_col_muted, LV_ALIGN_CENTER,   0,  60);
    g_sec_lbl[2] = make_lbl(g_p3_layer, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER,   0,  80, "OFF");

    // Full-screen polar hit layer for curved sectors (below central HOME medallion)
    g_p3_hit = lv_obj_create(g_p3_layer);
    lv_obj_set_size(g_p3_hit, 240, 240);
    lv_obj_center(g_p3_hit);
    lv_obj_set_style_bg_opa(g_p3_hit, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_p3_hit, 0, 0);
    lv_obj_set_style_pad_all(g_p3_hit, 0, 0);
    lv_obj_clear_flag(g_p3_hit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_p3_hit, on_p3_sector_event, LV_EVENT_ALL, nullptr);

    // Center bold crimson HOME medallion
    g_p3_home = make_icon_medallion(g_p3_layer, 72, 0, 0, &ui_ico_home_24, "HOME", 0, true, on_simple_action, const_cast<char *>("home"));
}

void build_page4_settings() {
    g_p4_layer = make_sublayer(g_pages_root);
    g_p4_title = make_lbl(g_p4_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -80, "SETTINGS");

    make_pill(g_p4_layer, 34, 28, -58, -48, "-", &lv_font_montserrat_16, 3, on_set_bl, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    g_set_bl_val = make_lbl(g_p4_layer, &lv_font_montserrat_14, g_col_text, LV_ALIGN_CENTER, 0, -48, "BL 16");
    make_pill(g_p4_layer, 34, 28,  58, -48, "+",              &lv_font_montserrat_16, 0, on_set_bl, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    lv_obj_t *rot_btn = make_pill(g_p4_layer, 72, 30, -40, -10, "ROT 0\xC2\xB0", &lv_font_montserrat_12, 1, nullptr, nullptr, &g_set_lbl_rot);
    lv_obj_add_event_cb(rot_btn, on_set_rot, LV_EVENT_SHORT_CLICKED, nullptr);
    lv_obj_add_event_cb(rot_btn, on_set_rot_long, LV_EVENT_LONG_PRESSED, nullptr);
    make_pill(g_p4_layer, 72, 30,  40, -10, "GIF ON",        &lv_font_montserrat_12, 2, on_set_gif, nullptr, &g_set_lbl_gif);

    lv_obj_t *slp_btn = make_pill(g_p4_layer, 72, 30, -40, 28, "SLP OFF", &lv_font_montserrat_12, 3, on_set_sleep, nullptr, &g_set_lbl_slp);
    lv_obj_add_event_cb(slp_btn, on_set_sleep_long, LV_EVENT_LONG_PRESSED, nullptr);
    make_pill(g_p4_layer, 72, 30,  40, 28, "INFO",    &lv_font_montserrat_12, 1, on_open_info);

    make_pill(g_p4_layer, 76, 26, 0, 66, "REBOOT", &lv_font_montserrat_12, 5, on_ask_reboot);
}

void build_ov_print() {
    g_ov_prt_layer = make_sublayer(g_ov_root);
    g_ov_prt_arc   = make_ring_arc(g_ov_prt_layer, 214, 7, 270, 360);
    g_ov_prt_title = make_lbl(g_ov_prt_layer, &lv_font_montserrat_14, g_col_text,  LV_ALIGN_CENTER, 0, -74, "PRINTING");
    g_ov_prt_sub   = make_lbl(g_ov_prt_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -58, "0%");

    g_ov_prt_btn_pause = make_icon_medallion(g_ov_prt_layer, 58, -44, -18, &ui_ico_pause_24,  "PAUSE",  5, true,  on_prt_pause_toggle, nullptr, &g_ov_prt_ico_pause, &g_ov_prt_lbl_pause);
    make_icon_medallion(g_ov_prt_layer,                      58,  44, -18, &ui_ico_nozzle_24, "TEMP",   7, false, on_prt_temp);
    make_icon_medallion(g_ov_prt_layer,                      58,   0,  34, &ui_ico_cross_20,  "CANCEL", 6, true,  on_prt_ask_cancel);

    make_pill(g_ov_prt_layer, 64, 22, 0, 82, "CLOSE", &lv_font_montserrat_12, 3, on_ov_close);
}

void build_ov_cancel() {
    g_ov_cancel_layer = make_sublayer(g_ov_root);
    g_ov_cancel_title = make_lbl(g_ov_cancel_layer, &lv_font_montserrat_16, g_col_err,   LV_ALIGN_CENTER, 0, -52, "CANCEL PRINT?");
    g_ov_cancel_sub   = make_lbl(g_ov_cancel_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -30, "Stop active job");

    make_icon_medallion(g_ov_cancel_layer, 60, -44, 18, &ui_ico_check_20, "KEEP", 4, true, on_cancel_keep);
    make_icon_medallion(g_ov_cancel_layer, 60,  44, 18, &ui_ico_cross_20, "STOP", 6, true, on_cancel_stop);
}

void build_ov_reboot() {
    g_ov_reboot_layer = make_sublayer(g_ov_root);
    g_ov_reboot_title = make_lbl(g_ov_reboot_layer, &lv_font_montserrat_16, g_col_warn,  LV_ALIGN_CENTER, 0, -52, "REBOOT?");
    g_ov_reboot_sub   = make_lbl(g_ov_reboot_layer, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, -30, "Print is unaffected");

    make_icon_medallion(g_ov_reboot_layer, 60, -44, 18, &ui_ico_cross_20, "NO",  7, false, on_ov_close);
    make_icon_medallion(g_ov_reboot_layer, 60,  44, 18, &ui_ico_check_20, "YES", 5, true,  on_reboot_yes);
}

void build_ov_info() {
    g_ov_info_layer = make_sublayer(g_ov_root);
    g_ov_info_title = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_muted,  LV_ALIGN_CENTER, 0, -76, "DEVICE INFO");
    g_ov_info_fw    = make_lbl(g_ov_info_layer, &lv_font_montserrat_14, g_col_accent, LV_ALIGN_CENTER, 0, -48, "FW v" KNOMI_FW_VERSION);
    g_ov_info_klip  = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_text,   LV_ALIGN_CENTER, 0, -26, "KLIPPER: --");
    g_ov_info_host  = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_bed,    LV_ALIGN_CENTER, 0,  -6, "USB 115200");
    g_ov_info_link  = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_muted,  LV_ALIGN_CENTER, 0,  14, "OK:0   BAD:0");
    g_ov_info_fs    = make_lbl(g_ov_info_layer, &lv_font_montserrat_12, g_col_muted,  LV_ALIGN_CENTER, 0,  34, "FS: --");

    make_pill(g_ov_info_layer, 68, 26, 0, 72, "BACK", &lv_font_montserrat_12, 3, on_ov_close);
}

void build_ov_rotation() {
    g_rotation_layer = make_sublayer(g_ov_root);
    g_rotation_title = make_lbl(g_rotation_layer, &lv_font_montserrat_14, g_col_text, LV_ALIGN_CENTER, 0, -73, "ROTATION");
    g_rotation_status = make_lbl(g_rotation_layer, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, 0, -45, "");
    lv_obj_set_style_text_align(g_rotation_status, LV_TEXT_ALIGN_CENTER, 0);

    g_rotation_controls = make_sublayer(g_rotation_layer);
    g_rotation_value = make_lbl(g_rotation_controls, &lv_font_montserrat_16, g_col_text, LV_ALIGN_CENTER, 0, -8, "");
    make_pill(g_rotation_controls, 44, 34, -62, -8, "-1\xC2\xB0", &lv_font_montserrat_12, 1, on_rotation_step,
              reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    make_pill(g_rotation_controls, 44, 34, 62, -8, "+1\xC2\xB0", &lv_font_montserrat_12, 1, on_rotation_step,
              reinterpret_cast<void *>(static_cast<intptr_t>(1)));
    make_pill(g_rotation_controls, 60, 26, -40, 32, "+90\xC2\xB0", &lv_font_montserrat_12, 1, on_rotation_step,
              reinterpret_cast<void *>(static_cast<intptr_t>(90)));
    make_pill(g_rotation_controls, 60, 26, 40, 32, "SAVE", &lv_font_montserrat_12, 4, on_rotation_save);
    make_pill(g_rotation_layer, 76, 26, 0, 69, "CANCEL", &lv_font_montserrat_12, 3, on_rotation_manual,
              nullptr, &g_rotation_exit_label);
}

void retheme_all() {
    lv_obj_set_style_text_color(g_rotation_title, g_col_text, 0);
    lv_obj_set_style_text_color(g_rotation_status, g_col_text, 0);
    lv_obj_set_style_text_color(g_rotation_value, g_col_text, 0);
    if (g_pages_ring) {
        lv_obj_set_style_arc_color(g_pages_ring, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_pages_ring, g_col_border, LV_PART_INDICATOR);
    }
    if (g_ov_root) lv_obj_set_style_bg_color(g_ov_root, g_col_bg, 0);
    if (g_ov_ring) {
        lv_obj_set_style_arc_color(g_ov_ring, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_ov_ring, g_col_border, LV_PART_INDICATOR);
    }

    for (size_t i = 0; i < g_med_count; ++i) apply_medallion_style(g_meds[i]);
    for (size_t i = 0; i < g_pill_count; ++i) {
        const PillRef &p = g_pills[i];
        lv_obj_set_style_bg_color(p.btn, g_col_surface, 0);
        lv_obj_set_style_border_color(p.btn, p.subtle_border ? g_col_border : role_color(p.role), 0);
        lv_obj_set_style_bg_color(p.btn, role_color(p.role), LV_STATE_PRESSED);
        if (p.lbl) lv_obj_set_style_text_color(p.lbl, g_col_text, 0);
    }

    if (g_p4_title) lv_obj_set_style_text_color(g_p4_title, g_col_muted, 0);
    if (g_ov_cancel_title) lv_obj_set_style_text_color(g_ov_cancel_title, g_col_err, 0);
    if (g_ov_cancel_sub)   lv_obj_set_style_text_color(g_ov_cancel_sub, g_col_muted, 0);
    if (g_ov_reboot_title) lv_obj_set_style_text_color(g_ov_reboot_title, g_col_warn, 0);
    if (g_ov_reboot_sub)   lv_obj_set_style_text_color(g_ov_reboot_sub, g_col_muted, 0);
    if (g_ov_info_title)   lv_obj_set_style_text_color(g_ov_info_title, g_col_muted, 0);

    refresh_temp_dial(g_p1_dial);
    refresh_p2_extrude();
    refresh_p3_move();
    refresh_p4_settings();
    refresh_ov_print();
    refresh_temp_dial(g_ov_dial);
    refresh_ov_info(false);
}

}  // namespace

void ui_menu_init(lv_obj_t *scr, DeviceConfig *cfg) {
    g_cfg_ptr = cfg;
    if (cfg) g_cfg_cache = *cfg;
    compute_palette(g_cfg_cache);
    g_med_count = 0;
    g_pill_count = 0;

    g_pages_root = make_sublayer(scr);
    g_pages_ring = make_ring_arc(g_pages_root, 218, 3, 270, 360);
    lv_arc_set_value(g_pages_ring, 1000);

    build_temp_dial(g_pages_root, g_p1_dial);
    build_page2_extrude();
    build_page3_move();
    build_page4_settings();
    set_hidden(g_pages_root, true);

    g_ov_root = lv_obj_create(scr);
    lv_obj_set_size(g_ov_root, 240, 240);
    lv_obj_center(g_ov_root);
    lv_obj_set_style_bg_color(g_ov_root, g_col_bg, 0);
    lv_obj_set_style_bg_opa(g_ov_root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_ov_root, 0, 0);
    lv_obj_set_style_pad_all(g_ov_root, 0, 0);
    lv_obj_clear_flag(g_ov_root, LV_OBJ_FLAG_SCROLLABLE);

    g_ov_ring = make_ring_arc(g_ov_root, 214, 3, 270, 360);
    lv_arc_set_value(g_ov_ring, 1000);

    build_ov_print();
    build_ov_cancel();
    build_temp_dial(g_ov_root, g_ov_dial);
    build_ov_reboot();
    build_ov_info();
    build_ov_rotation();

    retheme_all();
    show_overlay(Overlay::None);
}

void ui_menu_set_action_callback(UiActionCallback cb) { g_action_cb = cb; }
void ui_menu_set_config_callback(UiConfigChangedCallback cb) { g_cfg_cb = cb; }

void ui_menu_apply_config(const DeviceConfig &cfg) {
    if (g_overlay == Overlay::Rotation && cfg.rotation_deg != g_cfg_cache.rotation_deg) {
        show_overlay(Overlay::None);
    }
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

    // Only Page 4 (Settings) shows the generic outer ring; Pages 1..3 have bespoke AB-1 geometry
    set_hidden(g_pages_ring, page != 4);
    set_hidden(g_p1_dial.layer, page != 1);
    set_hidden(g_p2_layer, page != 2);
    set_hidden(g_p3_layer, page != 3);
    set_hidden(g_p4_layer, page != 4);

    if (page == 1) refresh_temp_dial(g_p1_dial);
    else if (page == 2) refresh_p2_extrude();
    else if (page == 3) refresh_p3_move();
    else if (page == 4) refresh_p4_settings();
}

bool ui_menu_has_overlay() { return g_overlay != Overlay::None; }

uint16_t ui_menu_rotation_angle(uint16_t saved) {
    return g_overlay == Overlay::Rotation ? g_rotation_preview : saved;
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

void ui_menu_force_close_overlay() { show_overlay(Overlay::None); }

void ui_menu_update(uint8_t active_page, const TelemetryState &state, const DeviceConfig &cfg, bool is_stale) {
    g_active_page = active_page;
    g_state_cache = state;
    g_cfg_cache = cfg;
    g_stale_cache = is_stale;

    if (g_overlay == Overlay::PrintControl) refresh_ov_print(false);
    else if (g_overlay == Overlay::TempDial) refresh_temp_dial(g_ov_dial, false);
    else if (g_overlay == Overlay::Info) refresh_ov_info(false);
    else if (g_overlay == Overlay::Rotation && g_rotation_sampling) update_auto_rotation();

    if (active_page == 1) refresh_temp_dial(g_p1_dial, false);
    else if (active_page == 2) refresh_p2_extrude(false);
    else if (active_page == 3) refresh_p3_move(false);
}
