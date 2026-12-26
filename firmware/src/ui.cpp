#include "ui.h"

#include <lvgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gif_manager.h"
#include "ui_assets.h"

namespace {

// Dynamic adaptive light/dark theme colors (Concept AB-1 Stealth Ring)
bool       g_is_light = false;
lv_color_t g_col_bg;
lv_color_t g_col_text;
lv_color_t g_col_muted;
lv_color_t g_col_card_bg;
lv_color_t g_col_divider;
lv_color_t g_col_tick;
lv_color_t g_col_accent;
lv_color_t g_col_accent_dk;
lv_color_t g_col_value;
lv_color_t g_col_bed;
lv_color_t g_col_bed_dk;
lv_color_t g_col_visor_fill;
lv_color_t g_col_visor_rim;
lv_color_t g_col_eye;
lv_color_t g_col_ok_txt;
lv_color_t g_col_warn_txt;
lv_color_t g_col_err_txt;

const lv_color_t COL_COMPLETE    = lv_color_hex(0x22C55E);
const lv_color_t COL_COMPLETE_DK = lv_color_hex(0x0B2E19);
const lv_color_t COL_AMBER       = lv_color_hex(0xF59E0B);
const lv_color_t COL_AMBER_DK    = lv_color_hex(0x3B2306);
const lv_color_t COL_ERROR       = lv_color_hex(0xEF4444);
const lv_color_t COL_RETRACT     = lv_color_hex(0xF472B6);

enum class AutoView : uint8_t {
    Face = 0,
    Heating,
    Printing,
    Gif,
    Uploading,
};

uint8_t g_page = 0;
uint32_t g_seen_gif_rev = 0;

// Page containers (0=Home, 1..4=ui_menu carousel pages, 5=Pro Telemetry)
lv_obj_t *g_page0 = nullptr;
lv_obj_t *g_page5 = nullptr;
lv_obj_t *g_dots[UI_PAGE_COUNT] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
TelemetryState g_last_state;
DeviceConfig   g_last_cfg;

// --- Page 0: Precision Ring + Meter ---
lv_obj_t       *g_p0_arc   = nullptr;
lv_obj_t       *g_p0_meter = nullptr;
lv_meter_scale_t *g_p0_scale = nullptr;

// Subview A: Original Concept A Stealth Visor + Expressive Multi-State Eyes
lv_obj_t *g_face_group         = nullptr;
lv_obj_t *g_visor_fill         = nullptr;
lv_obj_t *g_visor_rim          = nullptr;
lv_obj_t *g_eye_glow_l         = nullptr;
lv_obj_t *g_eye_glow_r         = nullptr;
lv_obj_t *g_eye_l              = nullptr;
lv_obj_t *g_eye_r              = nullptr;
const lv_img_dsc_t *g_eye_src_l = nullptr;
const lv_img_dsc_t *g_eye_src_r = nullptr;
lv_obj_t *g_face_status        = nullptr;
lv_obj_t *g_face_temp_bg       = nullptr;
lv_obj_t *g_face_temps         = nullptr;

// Subview B: Heating Gauge
lv_obj_t *g_heat_group  = nullptr;
lv_obj_t *g_heat_icon   = nullptr;
lv_obj_t *g_heat_actual = nullptr;
lv_obj_t *g_heat_title  = nullptr;
lv_obj_t *g_heat_bar    = nullptr;
lv_obj_t *g_heat_target = nullptr;

// Subview C: AB-1 Printing Screen
lv_obj_t *g_print_group    = nullptr;
lv_obj_t *g_print_file     = nullptr;
lv_obj_t *g_print_pct      = nullptr;
lv_obj_t *g_print_eta_bg   = nullptr;
lv_obj_t *g_print_eta      = nullptr;
lv_obj_t *g_print_meta     = nullptr;
lv_obj_t *g_print_temps_bg = nullptr;
lv_obj_t *g_print_ico_noz  = nullptr;
lv_obj_t *g_print_noz_lbl  = nullptr;
lv_obj_t *g_print_ico_bed  = nullptr;
lv_obj_t *g_print_bed_lbl  = nullptr;

// Subview D: Live PSRAM GIF Player
lv_obj_t *g_gif_group      = nullptr;
lv_obj_t *g_gif_obj        = nullptr;
lv_obj_t *g_gif_stale_bg   = nullptr;
lv_obj_t *g_gif_stale_lbl  = nullptr;
lv_obj_t *g_gif_temps_bg   = nullptr;
lv_obj_t *g_gif_temps_lbl  = nullptr;
char      g_active_gif[24] = "";
bool      g_gif_was_stale  = false;

// --- Page 5: Pro Telemetry ---
lv_obj_t *g_p2_arc       = nullptr;
lv_obj_t *g_p2_badge_bg  = nullptr;
lv_obj_t *g_p2_badge     = nullptr;
lv_obj_t *g_p2_noz_ico   = nullptr;
lv_obj_t *g_p2_noz_hdr   = nullptr;
lv_obj_t *g_p2_noz_val   = nullptr;
lv_obj_t *g_p2_noz_tgt   = nullptr;
lv_obj_t *g_p2_bed_ico   = nullptr;
lv_obj_t *g_p2_bed_hdr   = nullptr;
lv_obj_t *g_p2_bed_val   = nullptr;
lv_obj_t *g_p2_bed_tgt   = nullptr;
lv_obj_t *g_p2_div       = nullptr;
lv_obj_t *g_p2_spd_hdr   = nullptr;
lv_obj_t *g_p2_spd_val   = nullptr;
lv_obj_t *g_p2_ext_hdr   = nullptr;
lv_obj_t *g_p2_ext_val   = nullptr;
lv_obj_t *g_p2_acc       = nullptr;
lv_obj_t *g_p2_bottom    = nullptr;

// --- Global Action Toast Overlay ---
lv_obj_t *g_toast_bg     = nullptr;
lv_obj_t *g_toast_lbl    = nullptr;
uint32_t  g_toast_until       = 0;
uint8_t   g_gif_arc_mode      = 0;  // 0=none, 1=printing, 2=heat_nozzle, 3=heat_bed
bool      g_was_complete      = false;
uint32_t  g_complete_since_ms = 0;

bool is_light_hex(uint32_t hex) {
    const uint32_t r = (hex >> 16) & 0xFFU;
    const uint32_t g = (hex >> 8) & 0xFFU;
    const uint32_t b = hex & 0xFFU;
    return ((r * 299U + g * 587U + b * 114U) / 1000U) >= 145U;
}

lv_color_t dim_hex(uint32_t hex, float scale) {
    uint8_t r = static_cast<uint8_t>(((hex >> 16) & 0xFF) * scale);
    uint8_t g = static_cast<uint8_t>(((hex >> 8) & 0xFF) * scale);
    uint8_t b = static_cast<uint8_t>((hex & 0xFF) * scale);
    return lv_color_make(r, g, b);
}

void compute_palette(const DeviceConfig &cfg) {
    g_is_light       = is_light_hex(cfg.bg_hex);
    g_col_bg         = lv_color_hex(cfg.bg_hex);
    g_col_text       = g_is_light ? lv_color_hex(0x0F172A) : lv_color_hex(0xF8FAFC);
    g_col_muted      = g_is_light ? lv_color_hex(0x64748B) : lv_color_hex(0x94A3B8);
    g_col_card_bg    = g_is_light ? lv_color_hex(0xF1F5F9) : ((cfg.bg_hex == 0x000000) ? lv_color_hex(0x161B26) : dim_hex(cfg.bg_hex, 0.75f));
    g_col_divider    = g_is_light ? lv_color_hex(0xCBD5E1) : lv_color_hex(0x262E3D);
    g_col_tick       = g_is_light ? lv_color_hex(0xCBD5E1) : lv_color_hex(0x334155);
    g_col_accent     = (g_is_light && is_light_hex(cfg.accent_hex)) ? dim_hex(cfg.accent_hex, 0.55f) : lv_color_hex(cfg.accent_hex);
    g_col_value      = (g_is_light && is_light_hex(cfg.value_hex))  ? dim_hex(cfg.value_hex,  0.52f) : lv_color_hex(cfg.value_hex);
    g_col_bed        = (g_is_light && is_light_hex(cfg.bed_hex))    ? dim_hex(cfg.bed_hex,    0.55f) : lv_color_hex(cfg.bed_hex);
    g_col_accent_dk  = g_is_light ? lv_color_hex(0xE2E8F0) : lv_color_hex(0x1E2533);
    g_col_bed_dk     = g_is_light ? lv_color_hex(0xDBEAFE) : dim_hex(cfg.bed_hex, 0.25f);
    // Keep visor dark in both themes so glowing Stealth eyes always pop crisply
    g_col_visor_fill = g_is_light ? lv_color_hex(0x121826) : lv_color_hex(0x0B0F17);
    g_col_visor_rim  = g_is_light ? lv_color_hex(0x334155) : lv_color_hex(0x404A5C);
    g_col_eye        = lv_color_hex(0xFFE4E8);
    g_col_ok_txt     = g_is_light ? lv_color_hex(0x15803D) : lv_color_hex(0x22C55E);
    g_col_warn_txt   = g_is_light ? lv_color_hex(0xB45309) : lv_color_hex(0xF59E0B);
    g_col_err_txt    = g_is_light ? lv_color_hex(0xB91C1C) : lv_color_hex(0xEF4444);
}

void recolor_img(lv_obj_t *img, lv_color_t col, lv_opa_t opa = LV_OPA_COVER) {
    if (!img) return;
    lv_obj_set_style_img_recolor(img, col, 0);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_img_opa(img, opa, 0);
}

lv_obj_t *make_icon(lv_obj_t *parent, const lv_img_dsc_t *dsc, lv_color_t col, lv_align_t align, int16_t x, int16_t y, lv_opa_t opa = LV_OPA_COVER) {
    lv_obj_t *img = lv_img_create(parent);
    lv_img_set_src(img, dsc);
    recolor_img(img, col, opa);
    lv_obj_align(img, align, x, y);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    return img;
}

lv_obj_t *make_layer(lv_obj_t *parent) {
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_set_size(obj, 240, 240);
    lv_obj_center(obj);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, lv_align_t align, int16_t x, int16_t y, const char *text) {
    lv_obj_t *lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_color(lbl, color, 0);
    lv_label_set_text(lbl, text);
    lv_obj_align(lbl, align, x, y);
    return lbl;
}

void meter_hide_labels_cb(lv_event_t *e) {
    lv_obj_draw_part_dsc_t *dsc = lv_event_get_draw_part_dsc(e);
    if (dsc && dsc->part == LV_PART_TICKS && dsc->text != nullptr) {
        dsc->text[0] = '\0';
    }
}

void set_hidden(lv_obj_t *obj, bool hidden) {
    if (!obj) return;
    const bool is_hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (hidden == is_hidden) return;
    if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

void set_label_if_changed(lv_obj_t *lbl, const char *txt) {
    if (!lbl || !txt) return;
    const char *cur = lv_label_get_text(lbl);
    if (cur && strcmp(cur, txt) == 0) return;
    lv_label_set_text(lbl, txt);
}

void set_arc_if_changed(lv_obj_t *arc, int32_t val) {
    if (!arc) return;
    if (lv_arc_get_value(arc) == val) return;
    lv_arc_set_value(arc, val);
}

void set_bar_if_changed(lv_obj_t *bar, int32_t val) {
    if (!bar) return;
    if (lv_bar_get_value(bar) == val) return;
    lv_bar_set_value(bar, val, LV_ANIM_OFF);
}

void pause_gif_widget() {
    if (g_gif_obj) {
        lv_obj_del(g_gif_obj);
        g_gif_obj = nullptr;
    }
    g_active_gif[0] = '\0';
}

void refresh_page_visibility() {
    set_hidden(g_page0, g_page != 0);
    set_hidden(g_page5, g_page != 5);

    if (g_page != 0) {
        pause_gif_widget();
    }
    ui_menu_show_page(g_page, g_last_state, g_last_cfg);

    for (uint8_t i = 0; i < UI_PAGE_COUNT; ++i) {
        if (!g_dots[i]) continue;
        lv_obj_set_style_bg_color(g_dots[i], (i == g_page) ? g_col_accent : g_col_divider, 0);
        lv_obj_set_size(g_dots[i], (i == g_page) ? 8 : 4, 4);
    }
}

const char *friendly_state_label(const TelemetryState &state, bool is_stale, uint32_t now_ms, char *buf, size_t buf_sz) {
    if (!state.has_data) return "NO LINK";
    if (is_stale) {
        const uint32_t age_s = (now_ms - state.last_rx_ms) / 1000U;
        snprintf(buf, buf_sz, "STALE %lus", static_cast<unsigned long>(age_s));
        return buf;
    }
    if (strcmp(state.activity, "homing") == 0)  return "HOMING";
    if (strcmp(state.activity, "probing") == 0) return "PROBING";
    if (strcmp(state.activity, "qgling") == 0)  return "LEVELING";
    if (strcmp(state.klipper_state, "shutdown") == 0) return "SHUTDOWN";
    if (strcmp(state.klipper_state, "startup") == 0)  return "STARTUP";
    if (strcmp(state.klipper_state, "error") == 0)    return "KLIP ERR";
    if (strcmp(state.print_state, "printing") == 0)   return "PRINTING";
    if (strcmp(state.print_state, "standby") == 0)    return "STANDBY";
    if (strcmp(state.print_state, "paused") == 0)     return "PAUSED";
    if (strcmp(state.print_state, "complete") == 0)   return "COMPLETE";
    if (strcmp(state.print_state, "cancelled") == 0)  return "READY";
    if (strcmp(state.print_state, "offline") == 0)    return "NO KLIPPER";
    return state.print_state;
}

bool is_heating_nozzle(const TelemetryState &s) {
    if (strcmp(s.activity, "heating_nozzle") == 0) return true;
    return s.nozzle_target >= 40.0f && (s.nozzle_target - s.nozzle_temp) > 4.0f;
}

bool is_heating_bed(const TelemetryState &s) {
    if (strcmp(s.activity, "heating_bed") == 0) return true;
    return s.bed_target >= 35.0f && (s.bed_target - s.bed_temp) > 3.0f;
}

bool is_complete_display_active(const TelemetryState &state, const DeviceConfig &cfg, uint32_t now_ms) {
    if (strcmp(state.print_state, "complete") != 0) return false;
    if (cfg.complete_sec == 0) return true;
    if (!g_was_complete) return true;
    return (now_ms - g_complete_since_ms) < (static_cast<uint32_t>(cfg.complete_sec) * 1000UL);
}

const char *resolve_gif_slot(const TelemetryState &state, const DeviceConfig &cfg, bool is_stale, uint32_t now_ms) {
    if (!cfg.use_gifs || !gif_manager_ready() || gif_manager_is_uploading()) {
        return nullptr;
    }
    if (!state.has_data) {
        if (gif_manager_has_slot("voron"))   return "voron";
        if (gif_manager_has_slot("standby")) return "standby";
        return nullptr;
    }
    if (is_stale) {
        if (gif_manager_has_slot("standby")) return "standby";
        if (gif_manager_has_slot("voron"))   return "voron";
        return nullptr;
    }
    if (strcmp(state.activity, "homing") == 0 && gif_manager_has_slot("homing"))   return "homing";
    if (strcmp(state.activity, "probing") == 0 && gif_manager_has_slot("probing")) return "probing";
    if (strcmp(state.activity, "qgling") == 0 && gif_manager_has_slot("qgling"))   return "qgling";

    if (strcmp(state.klipper_state, "shutdown") == 0 ||
        strcmp(state.klipper_state, "error") == 0 ||
        strcmp(state.print_state, "error") == 0 ||
        strcmp(state.print_state, "offline") == 0) {
        return gif_manager_has_slot("error") ? "error" : nullptr;
    }
    if (is_heating_nozzle(state) && !(strcmp(state.print_state, "printing") == 0 && state.progress > 0.01f)) {
        if (gif_manager_has_slot("heating_nozzle")) return "heating_nozzle";
        if (gif_manager_has_slot("heating_bed"))    return "heating_bed";
        return nullptr;
    }
    if (is_heating_bed(state) && !(strcmp(state.print_state, "printing") == 0 && state.progress > 0.01f)) {
        if (gif_manager_has_slot("heating_bed"))    return "heating_bed";
        if (gif_manager_has_slot("heating_nozzle")) return "heating_nozzle";
        return nullptr;
    }
    if (strcmp(state.print_state, "printing") == 0) {
        if (cfg.print_gif) {
            if (gif_manager_has_slot("printing")) return "printing";
            if (gif_manager_has_slot("print"))    return "print";
        }
        return nullptr;
    }
    if (strcmp(state.print_state, "paused") == 0) {
        return gif_manager_has_slot("paused") ? "paused" : nullptr;
    }
    if (is_complete_display_active(state, cfg, now_ms)) {
        if (gif_manager_has_slot("printed"))  return "printed";
        if (gif_manager_has_slot("print_ok")) return "print_ok";
        return nullptr;
    }
    if (gif_manager_has_slot("standby")) return "standby";
    if (gif_manager_has_slot("voron"))   return "voron";
    return nullptr;
}

bool ensure_gif_playing(const char *slot) {
    const uint32_t rev = gif_manager_revision();
    if (g_gif_obj && strcmp(g_active_gif, slot) == 0 && g_seen_gif_rev == rev) {
        return true;
    }
    ui_stop_gif();
    const lv_img_dsc_t *dsc = gif_manager_load_slot(slot);
    if (!dsc) return false;

    g_gif_obj = lv_gif_create(g_gif_group);
    lv_gif_set_src(g_gif_obj, dsc);
    lv_gif_t *raw_gif = reinterpret_cast<lv_gif_t *>(g_gif_obj);
    if (!raw_gif || !raw_gif->gif) {
        ui_stop_gif();
        return false;
    }
    lv_obj_center(g_gif_obj);
    g_gif_was_stale = false;
    if (g_gif_stale_bg) lv_obj_move_foreground(g_gif_stale_bg);
    if (g_gif_temps_bg) lv_obj_move_foreground(g_gif_temps_bg);

    strncpy(g_active_gif, slot, sizeof(g_active_gif) - 1);
    g_active_gif[sizeof(g_active_gif) - 1] = '\0';
    g_seen_gif_rev = rev;
    return true;
}

AutoView select_auto_view(const TelemetryState &state, const DeviceConfig &cfg, bool is_stale, uint32_t now_ms, const char *&out_gif_slot) {
    out_gif_slot = nullptr;
    if (gif_manager_is_uploading()) return AutoView::Uploading;
    out_gif_slot = resolve_gif_slot(state, cfg, is_stale, now_ms);
    if (out_gif_slot != nullptr) return AutoView::Gif;
    if (!state.has_data || is_stale) return AutoView::Face;
    if (strcmp(state.klipper_state, "shutdown") == 0 ||
        strcmp(state.klipper_state, "error") == 0 ||
        strcmp(state.print_state, "offline") == 0) {
        return AutoView::Face;
    }
    if (is_heating_nozzle(state) || is_heating_bed(state)) {
        if (!(strcmp(state.print_state, "printing") == 0 && state.progress > 0.01f)) {
            return AutoView::Heating;
        }
    }
    if (strcmp(state.print_state, "printing") == 0) return AutoView::Printing;
    return AutoView::Face;
}

void build_page0(lv_obj_t *scr) {
    g_page0 = make_layer(scr);

    // Subtle precision dial tick ring behind subviews (hidden during GIF playback)
    g_p0_meter = lv_meter_create(g_page0);
    lv_obj_set_size(g_p0_meter, 200, 200);
    lv_obj_center(g_p0_meter);
    lv_obj_set_style_bg_opa(g_p0_meter, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_p0_meter, 0, 0);
    lv_obj_set_style_pad_all(g_p0_meter, 0, 0);
    lv_obj_set_style_text_opa(g_p0_meter, LV_OPA_TRANSP, LV_PART_TICKS);
    lv_obj_remove_style(g_p0_meter, nullptr, LV_PART_INDICATOR);
    lv_obj_clear_flag(g_p0_meter, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_p0_meter, meter_hide_labels_cb, LV_EVENT_DRAW_PART_BEGIN, nullptr);
    g_p0_scale = lv_meter_add_scale(g_p0_meter);
    lv_meter_set_scale_ticks(g_p0_meter, g_p0_scale, 61, 1, 5, g_col_tick);
    lv_meter_set_scale_major_ticks(g_p0_meter, g_p0_scale, 5, 2, 8, g_col_tick, 0);
    lv_meter_set_scale_range(g_p0_meter, g_p0_scale, 0, 60, 360, 270);

    // Outer AB-1 crisp flat ring arc
    g_p0_arc = lv_arc_create(g_page0);
    lv_obj_set_size(g_p0_arc, 218, 218);
    lv_obj_center(g_p0_arc);
    lv_arc_set_rotation(g_p0_arc, 270);
    lv_arc_set_bg_angles(g_p0_arc, 0, 360);
    lv_arc_set_range(g_p0_arc, 0, 1000);
    lv_arc_set_value(g_p0_arc, 1000);
    lv_obj_remove_style(g_p0_arc, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(g_p0_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(g_p0_arc, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_p0_arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_p0_arc, true, LV_PART_INDICATOR);

    // Subview A: Original Concept A Stealth Visor + Expressive Multi-State Eyes
    // Rim sits ABOVE eyes & glow so glow never bleeds across the frame
    g_face_group = make_layer(g_page0);
    g_visor_fill = make_icon(g_face_group, &ui_visor_fill_148x64,  g_col_visor_fill, LV_ALIGN_CENTER, 0, -14);
    g_eye_glow_l = make_icon(g_face_group, &ui_visor_glow_48x36,   g_col_accent,     LV_ALIGN_CENTER, -31, -14, LV_OPA_60);
    g_eye_glow_r = make_icon(g_face_group, &ui_visor_glow_48x36,   g_col_accent,     LV_ALIGN_CENTER,  31, -14, LV_OPA_60);
    g_eye_l      = make_icon(g_face_group, &ui_eye_standby_32x20,  g_col_eye,        LV_ALIGN_CENTER, -31, -14);
    g_eye_r      = make_icon(g_face_group, &ui_eye_standby_32x20,  g_col_eye,        LV_ALIGN_CENTER,  31, -14);
    g_visor_rim  = make_icon(g_face_group, &ui_visor_rim_148x64,   g_col_visor_rim,  LV_ALIGN_CENTER, 0, -14);
    g_eye_src_l  = &ui_eye_standby_32x20;
    g_eye_src_r  = &ui_eye_standby_32x20;

    g_face_status = make_label(g_face_group, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, 30, "NO LINK");

    g_face_temp_bg = lv_obj_create(g_face_group);
    lv_obj_set_size(g_face_temp_bg, 124, 22);
    lv_obj_align(g_face_temp_bg, LV_ALIGN_CENTER, 0, 54);
    lv_obj_set_style_radius(g_face_temp_bg, 11, 0);
    lv_obj_set_style_bg_color(g_face_temp_bg, g_col_card_bg, 0);
    lv_obj_set_style_bg_opa(g_face_temp_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_face_temp_bg, 1, 0);
    lv_obj_set_style_border_color(g_face_temp_bg, g_col_divider, 0);
    lv_obj_set_style_pad_all(g_face_temp_bg, 0, 0);
    lv_obj_clear_flag(g_face_temp_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_face_temps = make_label(g_face_temp_bg, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, 0, 0, "USB 115200");

    // Subview B: Crisp AB-1 Heating Gauge
    g_heat_group  = make_layer(g_page0);
    g_heat_icon   = make_icon(g_heat_group, &ui_ico_nozzle_24, g_col_accent, LV_ALIGN_TOP_MID, 0, 36);
    g_heat_title  = make_label(g_heat_group, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, 0, 64, "HEATING NOZZLE");
    g_heat_actual = make_label(g_heat_group, &lv_font_montserrat_48, g_col_text,  LV_ALIGN_CENTER,  0, -6, "0\xC2\xB0");
    g_heat_bar    = lv_bar_create(g_heat_group);
    lv_obj_set_size(g_heat_bar, 124, 10);
    lv_obj_align(g_heat_bar, LV_ALIGN_CENTER, 0, 30);
    lv_bar_set_range(g_heat_bar, 0, 100);
    lv_obj_set_style_radius(g_heat_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(g_heat_bar, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_heat_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_heat_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    g_heat_target = make_label(g_heat_group, &lv_font_montserrat_16, g_col_muted, LV_ALIGN_CENTER, 0, 56, "/ 220\xC2\xB0");

    // Subview C: AB-1 Printing Screen (uncluttered, zero arc/edge collisions)
    g_print_group = make_layer(g_page0);
    g_print_file  = make_label(g_print_group, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, 0, 40, "PRINTING");
    g_print_pct   = make_label(g_print_group, &lv_font_montserrat_48, g_col_text,  LV_ALIGN_TOP_MID, 0, 56, "0%");

    g_print_eta_bg = lv_obj_create(g_print_group);
    lv_obj_set_size(g_print_eta_bg, 86, 20);
    lv_obj_align(g_print_eta_bg, LV_ALIGN_CENTER, 0, 10);
    lv_obj_set_style_radius(g_print_eta_bg, 10, 0);
    lv_obj_set_style_bg_color(g_print_eta_bg, g_col_card_bg, 0);
    lv_obj_set_style_bg_opa(g_print_eta_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_print_eta_bg, 1, 0);
    lv_obj_set_style_border_color(g_print_eta_bg, g_col_divider, 0);
    lv_obj_set_style_pad_all(g_print_eta_bg, 0, 0);
    lv_obj_clear_flag(g_print_eta_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_print_eta = make_label(g_print_eta_bg, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, 0, 0, "--");

    g_print_meta = make_label(g_print_group, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER, 0, 32, "FAN --");

    g_print_temps_bg = lv_obj_create(g_print_group);
    lv_obj_set_size(g_print_temps_bg, 118, 24);
    lv_obj_align(g_print_temps_bg, LV_ALIGN_CENTER, 0, 58);
    lv_obj_set_style_radius(g_print_temps_bg, 12, 0);
    lv_obj_set_style_bg_color(g_print_temps_bg, g_col_card_bg, 0);
    lv_obj_set_style_bg_opa(g_print_temps_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_print_temps_bg, 1, 0);
    lv_obj_set_style_border_color(g_print_temps_bg, g_col_divider, 0);
    lv_obj_set_style_pad_all(g_print_temps_bg, 0, 0);
    lv_obj_clear_flag(g_print_temps_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_print_ico_noz = make_icon(g_print_temps_bg, &ui_ico_nozzle_16, g_col_accent, LV_ALIGN_CENTER, -42, 0);
    g_print_noz_lbl = make_label(g_print_temps_bg, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, -18, 0, "0\xC2\xB0");
    g_print_ico_bed = make_icon(g_print_temps_bg, &ui_ico_bed_16, g_col_bed, LV_ALIGN_CENTER, 14, 0);
    g_print_bed_lbl = make_label(g_print_temps_bg, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, 38, 0, "0\xC2\xB0");

    // Subview D: GIF Player + optional STALE pill & adaptive temp pill
    g_gif_group = make_layer(g_page0);
    g_gif_stale_bg = lv_obj_create(g_gif_group);
    lv_obj_set_size(g_gif_stale_bg, 114, 24);
    lv_obj_align(g_gif_stale_bg, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_set_style_radius(g_gif_stale_bg, 12, 0);
    lv_obj_set_style_border_width(g_gif_stale_bg, 0, 0);
    lv_obj_set_style_pad_all(g_gif_stale_bg, 0, 0);
    lv_obj_set_style_bg_color(g_gif_stale_bg, COL_AMBER_DK, 0);
    lv_obj_set_style_bg_opa(g_gif_stale_bg, LV_OPA_90, 0);
    lv_obj_clear_flag(g_gif_stale_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_gif_stale_lbl = make_label(g_gif_stale_bg, &lv_font_montserrat_12, COL_AMBER, LV_ALIGN_CENTER, 0, 0, "NO LINK");
    set_hidden(g_gif_stale_bg, true);

    g_gif_temps_bg = lv_obj_create(g_gif_group);
    lv_obj_set_size(g_gif_temps_bg, 134, 22);
    lv_obj_align(g_gif_temps_bg, LV_ALIGN_CENTER, 0, 64);
    lv_obj_set_style_radius(g_gif_temps_bg, 11, 0);
    lv_obj_set_style_border_width(g_gif_temps_bg, 1, 0);
    lv_obj_set_style_border_color(g_gif_temps_bg, g_col_divider, 0);
    lv_obj_set_style_bg_color(g_gif_temps_bg, g_col_card_bg, 0);
    lv_obj_set_style_bg_opa(g_gif_temps_bg, LV_OPA_80, 0);
    lv_obj_set_style_pad_all(g_gif_temps_bg, 0, 0);
    lv_obj_clear_flag(g_gif_temps_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_gif_temps_lbl = make_label(g_gif_temps_bg, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, 0, 0, "");
    set_hidden(g_gif_temps_bg, true);
}

void build_page5(lv_obj_t *scr) {
    g_page5 = make_layer(scr);

    g_p2_arc = lv_arc_create(g_page5);
    lv_obj_set_size(g_p2_arc, 216, 216);
    lv_obj_center(g_p2_arc);
    lv_arc_set_rotation(g_p2_arc, 135);
    lv_arc_set_bg_angles(g_p2_arc, 0, 270);
    lv_arc_set_range(g_p2_arc, 0, 1000);
    lv_arc_set_value(g_p2_arc, 0);
    lv_obj_remove_style(g_p2_arc, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(g_p2_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(g_p2_arc, 7, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_p2_arc, 7, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_p2_arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(g_p2_arc, true, LV_PART_INDICATOR);

    g_p2_badge_bg = lv_obj_create(g_page5);
    lv_obj_set_size(g_p2_badge_bg, 82, 18);
    lv_obj_align(g_p2_badge_bg, LV_ALIGN_TOP_MID, 0, 36);
    lv_obj_set_style_radius(g_p2_badge_bg, 9, 0);
    lv_obj_set_style_border_width(g_p2_badge_bg, 1, 0);
    lv_obj_set_style_border_color(g_p2_badge_bg, g_col_divider, 0);
    lv_obj_set_style_pad_all(g_p2_badge_bg, 0, 0);
    lv_obj_set_style_bg_opa(g_p2_badge_bg, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_p2_badge_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_p2_badge = make_label(g_p2_badge_bg, &lv_font_montserrat_12, g_col_text, LV_ALIGN_CENTER, 0, 0, "NO LINK");

    g_p2_noz_ico = make_icon(g_page5, &ui_ico_nozzle_16, g_col_accent, LV_ALIGN_TOP_MID, -56, 60);
    g_p2_noz_hdr = make_label(g_page5, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, -32, 61, "NOZ");
    g_p2_noz_val = make_label(g_page5, &lv_font_montserrat_24, g_col_text,  LV_ALIGN_TOP_MID, -40, 77, "--");
    g_p2_noz_tgt = make_label(g_page5, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, -40, 102, "OFF");

    g_p2_bed_ico = make_icon(g_page5, &ui_ico_bed_16, g_col_bed, LV_ALIGN_TOP_MID, 24, 60);
    g_p2_bed_hdr = make_label(g_page5, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, 48, 61, "BED");
    g_p2_bed_val = make_label(g_page5, &lv_font_montserrat_24, g_col_text,  LV_ALIGN_TOP_MID, 40, 77, "--");
    g_p2_bed_tgt = make_label(g_page5, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, 40, 102, "OFF");

    g_p2_div = lv_obj_create(g_page5);
    lv_obj_set_size(g_p2_div, 136, 1);
    lv_obj_align(g_p2_div, LV_ALIGN_TOP_MID, 0, 120);
    lv_obj_set_style_bg_color(g_p2_div, g_col_divider, 0);
    lv_obj_set_style_bg_opa(g_p2_div, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_p2_div, 0, 0);

    g_p2_spd_hdr = make_label(g_page5, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, -40, 126, "SPEED");
    g_p2_spd_val = make_label(g_page5, &lv_font_montserrat_20, g_col_text,  LV_ALIGN_TOP_MID, -40, 141, "--");

    g_p2_ext_hdr = make_label(g_page5, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID,  40, 126, "EXTRUDE");
    g_p2_ext_val = make_label(g_page5, &lv_font_montserrat_20, g_col_text,  LV_ALIGN_TOP_MID,  40, 141, "--");

    g_p2_acc    = make_label(g_page5, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID,    0, 167, "ACC --");
    g_p2_bottom = make_label(g_page5, &lv_font_montserrat_14, g_col_accent, LV_ALIGN_BOTTOM_MID, 0, -34, "0.0%");
}

void update_page0(const TelemetryState &state, const DeviceConfig &cfg, uint32_t now_ms, bool is_stale) {
    static AutoView s_last_view = AutoView::Face;
    char buf[44];
    const char *gif_slot = nullptr;
    AutoView view = select_auto_view(state, cfg, is_stale, now_ms, gif_slot);

    if (view == AutoView::Gif && gif_slot != nullptr) {
        if (!ensure_gif_playing(gif_slot)) {
            view = AutoView::Face;
        }
    }
    if (view != AutoView::Gif) {
        ui_stop_gif();
    }

    const bool view_changed = (view != s_last_view);
    s_last_view = view;

    const bool gif_is_printing = (view == AutoView::Gif) && (strcmp(state.print_state, "printing") == 0);
    const bool gif_is_heat_noz = (view == AutoView::Gif) && !gif_is_printing && !is_stale && is_heating_nozzle(state);
    const bool gif_is_heat_bed = (view == AutoView::Gif) && !gif_is_printing && !is_stale && !gif_is_heat_noz && is_heating_bed(state);
    const bool gif_has_progress_arc = gif_is_printing || gif_is_heat_noz || gif_is_heat_bed;

    set_hidden(g_face_group,  view != AutoView::Face);
    set_hidden(g_heat_group,  view != AutoView::Heating && view != AutoView::Uploading);
    set_hidden(g_print_group, view != AutoView::Printing);
    set_hidden(g_gif_group,   view != AutoView::Gif);
    // Keep precision tick ring exclusively on Standby/Visor so Printing & Heating stay airy
    set_hidden(g_p0_meter,    view != AutoView::Face);
    set_hidden(g_p0_arc,      view == AutoView::Gif && !gif_has_progress_arc);

    if (view == AutoView::Uploading) {
        uint32_t done = 0, total = 1;
        char slot_name[24] = "";
        gif_manager_upload_progress(done, total, slot_name, sizeof(slot_name));
        const float ratio = (total > 0) ? fminf(1.0f, static_cast<float>(done) / static_cast<float>(total)) : 0.0f;
        const int pct = static_cast<int>(lroundf(ratio * 100.0f));

        if (view_changed) {
            lv_obj_set_style_arc_width(g_p0_arc, 8, LV_PART_MAIN);
            lv_obj_set_style_arc_width(g_p0_arc, 8, LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
            lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(g_heat_bar, g_col_accent_dk, LV_PART_MAIN);
            lv_obj_set_style_bg_color(g_heat_bar, g_col_accent, LV_PART_INDICATOR);
            lv_img_set_src(g_heat_icon, &ui_ico_arrow_up_24);
            recolor_img(g_heat_icon, g_col_accent);
        }
        set_arc_if_changed(g_p0_arc, static_cast<int32_t>(lroundf(ratio * 1000.0f)));
        set_bar_if_changed(g_heat_bar, pct);
        snprintf(buf, sizeof(buf), "%d%%", pct);
        set_label_if_changed(g_heat_actual, buf);
        set_label_if_changed(g_heat_title, "UPDATING GIF");
        snprintf(buf, sizeof(buf), "%s.gif", slot_name[0] ? slot_name : "file");
        set_label_if_changed(g_heat_target, buf);
        return;
    }

    if (view == AutoView::Gif) {
        if (gif_has_progress_arc) {
            const uint8_t want_mode = gif_is_printing ? 1 : (gif_is_heat_noz ? 2 : 3);
            const lv_color_t arc_col = (want_mode == 3) ? g_col_bed : g_col_accent;
            const lv_color_t arc_dk  = (want_mode == 3) ? g_col_bed_dk : g_col_accent_dk;
            if (view_changed || want_mode != g_gif_arc_mode) {
                lv_obj_set_style_arc_width(g_p0_arc, 9, LV_PART_MAIN);
                lv_obj_set_style_arc_width(g_p0_arc, 9, LV_PART_INDICATOR);
                lv_obj_set_style_arc_color(g_p0_arc, arc_dk, LV_PART_MAIN);
                lv_obj_set_style_arc_color(g_p0_arc, arc_col, LV_PART_INDICATOR);
                lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
                g_gif_arc_mode = want_mode;
            }
            float ratio = 0.0f;
            if (gif_is_printing) {
                ratio = state.progress;
            } else if (gif_is_heat_noz && state.nozzle_target > 1.0f) {
                ratio = state.nozzle_temp / state.nozzle_target;
            } else if (gif_is_heat_bed && state.bed_target > 1.0f) {
                ratio = state.bed_temp / state.bed_target;
            }
            ratio = fmaxf(0.0f, fminf(1.0f, ratio));
            set_arc_if_changed(g_p0_arc, static_cast<int32_t>(lroundf(ratio * 1000.0f)));
            lv_obj_move_foreground(g_p0_arc);
        } else {
            g_gif_arc_mode = 0;
        }
        const bool show_stale = (!state.has_data || is_stale);
        set_hidden(g_gif_stale_bg, !show_stale);
        if (show_stale) {
            set_label_if_changed(g_gif_stale_lbl, friendly_state_label(state, is_stale, now_ms, buf, sizeof(buf)));
        }
        if (g_gif_obj && show_stale != g_gif_was_stale) {
            lv_obj_set_style_img_opa(g_gif_obj, show_stale ? LV_OPA_50 : LV_OPA_COVER, 0);
            g_gif_was_stale = show_stale;
        }
        const bool show_standby_temps = (strcmp(g_active_gif, "standby") == 0 || strcmp(g_active_gif, "voron") == 0);
        const bool show_temps = cfg.gif_temps && state.has_data && (show_standby_temps || gif_is_heat_noz || gif_is_heat_bed);
        set_hidden(g_gif_temps_bg, !show_temps);
        if (show_temps) {
            if (gif_is_heat_noz) {
                snprintf(buf, sizeof(buf), "N %.0f\xC2\xB0 / %.0f\xC2\xB0", state.nozzle_temp, state.nozzle_target);
            } else if (gif_is_heat_bed) {
                snprintf(buf, sizeof(buf), "B %.0f\xC2\xB0 / %.0f\xC2\xB0", state.bed_temp, state.bed_target);
            } else if (state.has_chamber) {
                snprintf(buf, sizeof(buf), "N %.0f\xC2\xB0  B %.0f\xC2\xB0  C %.0f\xC2\xB0",
                         state.nozzle_temp, state.bed_temp, state.chamber_temp);
            } else {
                snprintf(buf, sizeof(buf), "N %.0f\xC2\xB0   B %.0f\xC2\xB0", state.nozzle_temp, state.bed_temp);
            }
            set_label_if_changed(g_gif_temps_lbl, buf);
        }
        return;
    }

    if (view == AutoView::Printing) {
        static bool s_prt_styled = false;
        if (view_changed || !s_prt_styled) {
            lv_obj_set_style_arc_width(g_p0_arc, 9, LV_PART_MAIN);
            lv_obj_set_style_arc_width(g_p0_arc, 9, LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
            lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
            s_prt_styled = true;
        }
        set_arc_if_changed(g_p0_arc, static_cast<int32_t>(lroundf(state.progress * 1000.0f)));

        if (state.filename[0] != '\0') {
            char fbuf[14];
            strncpy(fbuf, state.filename, 12);
            fbuf[12] = '\0';
            set_label_if_changed(g_print_file, fbuf);
        } else {
            set_label_if_changed(g_print_file, "PRINTING");
        }

        snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(lroundf(state.progress * 100.0f)));
        set_label_if_changed(g_print_pct, buf);

        if (state.remaining_sec > 0) {
            const unsigned long h = state.remaining_sec / 3600UL;
            const unsigned long m = (state.remaining_sec % 3600UL) / 60UL;
            if (h > 0) snprintf(buf, sizeof(buf), "%luh %02lum LEFT", h, m);
            else snprintf(buf, sizeof(buf), "%lum LEFT", m > 0 ? m : 1UL);
        } else if (state.elapsed_sec > 0) {
            const unsigned long h = state.elapsed_sec / 3600UL;
            const unsigned long m = (state.elapsed_sec % 3600UL) / 60UL;
            if (h > 0) snprintf(buf, sizeof(buf), "%luh %02lum", h, m);
            else snprintf(buf, sizeof(buf), "%lum %02lus", m, static_cast<unsigned long>(state.elapsed_sec % 60UL));
        } else {
            snprintf(buf, sizeof(buf), "%.0f mm/s", fabsf(state.live_velocity));
        }
        set_label_if_changed(g_print_eta, buf);

        if (state.layer_tot > 0 && state.fan_pct >= 0) {
            snprintf(buf, sizeof(buf), "L %u/%u \xE2\x80\xA2 %d%%",
                     static_cast<unsigned>(state.layer_cur),
                     static_cast<unsigned>(state.layer_tot),
                     static_cast<int>(state.fan_pct));
        } else if (state.layer_tot > 0) {
            snprintf(buf, sizeof(buf), "LAYER %u / %u",
                     static_cast<unsigned>(state.layer_cur),
                     static_cast<unsigned>(state.layer_tot));
        } else if (state.fan_pct >= 0) {
            snprintf(buf, sizeof(buf), "%.0f mm/s \xE2\x80\xA2 %d%%",
                     fabsf(state.live_velocity),
                     static_cast<int>(state.fan_pct));
        } else {
            snprintf(buf, sizeof(buf), "%.0f mm/s", fabsf(state.live_velocity));
        }
        set_label_if_changed(g_print_meta, buf);

        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.nozzle_temp);
        set_label_if_changed(g_print_noz_lbl, buf);
        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.bed_temp);
        set_label_if_changed(g_print_bed_lbl, buf);
        return;
    }

    if (view == AutoView::Heating) {
        const bool nozzle = is_heating_nozzle(state);
        const float actual = nozzle ? state.nozzle_temp : state.bed_temp;
        const float target = nozzle ? state.nozzle_target : state.bed_target;
        const float ratio = (target > 1.0f) ? fmaxf(0.0f, fminf(1.0f, actual / target)) : 0.0f;

        const lv_color_t heat_col = nozzle ? g_col_accent : g_col_bed;
        const lv_color_t heat_dk  = nozzle ? g_col_accent_dk : g_col_bed_dk;
        static int8_t s_last_heat_noz = -1;
        if (view_changed || s_last_heat_noz != (nozzle ? 1 : 0)) {
            lv_obj_set_style_arc_width(g_p0_arc, 9, LV_PART_MAIN);
            lv_obj_set_style_arc_width(g_p0_arc, 9, LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(g_p0_arc, heat_dk, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, heat_col, LV_PART_INDICATOR);
            lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_img_set_src(g_heat_icon, nozzle ? &ui_ico_nozzle_24 : &ui_ico_bed_24);
            recolor_img(g_heat_icon, heat_col);
            lv_obj_set_style_bg_color(g_heat_bar, heat_dk, LV_PART_MAIN);
            lv_obj_set_style_bg_color(g_heat_bar, heat_col, LV_PART_INDICATOR);
            s_last_heat_noz = nozzle ? 1 : 0;
        }
        set_arc_if_changed(g_p0_arc, static_cast<int32_t>(lroundf(ratio * 1000.0f)));
        set_bar_if_changed(g_heat_bar, static_cast<int32_t>(lroundf(ratio * 100.0f)));

        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", actual);
        set_label_if_changed(g_heat_actual, buf);
        set_label_if_changed(g_heat_title, nozzle ? "HEATING NOZZLE" : "HEATING BED");
        snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", target);
        set_label_if_changed(g_heat_target, buf);
        return;
    }

    // Subview A: Original Concept A Stealth Visor + Distinct Multi-State Eye Expressions
    const bool is_err = (!is_stale && state.has_data &&
                         (strcmp(state.klipper_state, "shutdown") == 0 ||
                          strcmp(state.klipper_state, "error") == 0 ||
                          strcmp(state.print_state, "error") == 0 ||
                          strcmp(state.print_state, "offline") == 0));
    const bool is_done    = (!is_stale && state.has_data && is_complete_display_active(state, cfg, now_ms));
    const bool is_paused  = (!is_stale && state.has_data && strcmp(state.print_state, "paused") == 0);
    const bool is_homing  = (!is_stale && state.has_data &&
                             (strcmp(state.activity, "homing") == 0 || strcmp(state.klipper_state, "startup") == 0));
    const bool is_probing = (!is_stale && state.has_data && strcmp(state.activity, "probing") == 0);
    const bool is_qgling  = (!is_stale && state.has_data && strcmp(state.activity, "qgling") == 0);

    // Crisp thin AB-1 outer ring (only restyle when mode or quantized opacity changes)
    static uint8_t s_ring_mode = 255;
    static lv_opa_t s_ring_opa = 255;
    const uint8_t ring_mode = (is_stale || !state.has_data) ? 1 : (is_err ? 2 : (is_done ? 3 : (is_paused ? 4 : ((is_probing || is_qgling) ? 5 : 0))));
    lv_opa_t want_opa = LV_OPA_COVER;
    if (ring_mode == 1) want_opa = LV_OPA_70;
    else if (ring_mode == 0) {
        const float pulse = 0.78f + 0.22f * sinf(static_cast<float>(now_ms) * 0.0022f);
        want_opa = static_cast<lv_opa_t>((static_cast<uint16_t>(lroundf(pulse * 255.0f)) / 8U) * 8U);
    }

    if (view_changed || ring_mode != s_ring_mode || want_opa != s_ring_opa) {
        if (view_changed || s_ring_mode == 255) {
            lv_obj_set_style_arc_width(g_p0_arc, 4, LV_PART_MAIN);
            lv_obj_set_style_arc_width(g_p0_arc, 4, LV_PART_INDICATOR);
        }
        if (ring_mode == 1) {
            lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER_DK, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER, LV_PART_INDICATOR);
        } else if (ring_mode == 2) {
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, COL_ERROR, LV_PART_INDICATOR);
        } else if (ring_mode == 3) {
            lv_obj_set_style_arc_color(g_p0_arc, COL_COMPLETE_DK, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, COL_COMPLETE, LV_PART_INDICATOR);
        } else if (ring_mode == 4) {
            lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER_DK, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER, LV_PART_INDICATOR);
        } else if (ring_mode == 5) {
            lv_obj_set_style_arc_color(g_p0_arc, g_col_bed_dk, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, g_col_bed, LV_PART_INDICATOR);
        } else {
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
        }
        lv_obj_set_style_arc_opa(g_p0_arc, want_opa, LV_PART_INDICATOR);
        s_ring_mode = ring_mode;
        s_ring_opa = want_opa;
    }
    set_arc_if_changed(g_p0_arc, (ring_mode == 4) ? static_cast<int32_t>(lroundf(state.progress * 1000.0f)) : 1000);

    // Pick crisp distinct eye bitmap + motion per state (no zoom distortion!)
    const lv_img_dsc_t *src_l = &ui_eye_standby_32x20;
    const lv_img_dsc_t *src_r = &ui_eye_standby_32x20;
    int16_t gx = 0;
    int16_t gy_l = -14;
    int16_t gy_r = -14;
    lv_color_t glow_col = g_col_accent;
    lv_color_t eye_col  = g_col_eye;
    lv_opa_t glow_opa   = LV_OPA_60;

    if (is_stale || !state.has_data) {
        src_l = src_r = &ui_eye_sleepy_32x12;
        glow_col = COL_AMBER;
        eye_col  = lv_color_hex(0xFEF3C7);
        glow_opa = LV_OPA_40;
        gy_l = gy_r = -12;
    } else if (is_err) {
        src_l = &ui_eye_err_l_32x18;
        src_r = &ui_eye_err_r_32x18;
        glow_col = COL_ERROR;
        eye_col  = lv_color_hex(0xFEE2E2);
        glow_opa = LV_OPA_80;
    } else if (is_paused) {
        src_l = src_r = &ui_eye_sleepy_32x12;
        glow_col = COL_AMBER;
        eye_col  = lv_color_hex(0xFEF3C7);
        glow_opa = LV_OPA_50;
        gy_l = gy_r = -12;
    } else if (is_done) {
        src_l = src_r = &ui_eye_happy_34x20;
        glow_col = COL_COMPLETE;
        eye_col  = lv_color_hex(0xDCFCE7);
        glow_opa = LV_OPA_70;
        const int16_t bob = static_cast<int16_t>(lroundf(2.5f * sinf(static_cast<float>(now_ms) * 0.006f)));
        gy_l = gy_r = static_cast<int16_t>(-15 + bob);
    } else if (is_homing) {
        src_l = src_r = &ui_eye_alert_30x28;
        gx = static_cast<int16_t>(lroundf(5.0f * sinf(static_cast<float>(now_ms) * 0.0055f)));
        glow_opa = LV_OPA_70;
    } else if (is_probing || is_qgling) {
        src_l = src_r = &ui_eye_focus_34x12;
        glow_col = g_col_bed;
        eye_col  = lv_color_hex(0xDBEAFE);
        glow_opa = LV_OPA_60;
        gx = static_cast<int16_t>(lroundf(5.0f * sinf(static_cast<float>(now_ms) * 0.0038f)));
        if (is_qgling) {
            const int16_t tilt = static_cast<int16_t>(lroundf(3.0f * sinf(static_cast<float>(now_ms) * 0.005f)));
            gy_l = static_cast<int16_t>(-14 + tilt);
            gy_r = static_cast<int16_t>(-14 - tilt);
        } else {
            gy_l = gy_r = -12;
        }
    } else {
        const uint32_t glance_phase = (now_ms / 2000U) % 5U;
        if (glance_phase == 1) gx = -5;
        else if (glance_phase == 3) gx = 5;
        const uint32_t blink_mod = now_ms % 4200U;
        if (blink_mod > 4030U && blink_mod < 4160U) {
            src_l = src_r = &ui_eye_blink_32x6;
            glow_opa = LV_OPA_20;
            gy_l = gy_r = -12;
        }
    }

    static int16_t s_last_gx = 999, s_last_gyl = 999, s_last_gyr = 999;
    static uint32_t s_last_glow_hex = 0xFFFFFFFFU, s_last_eye_hex = 0xFFFFFFFFU;
    static lv_opa_t s_last_glow_opa = 255;

    if (src_l != g_eye_src_l) { lv_img_set_src(g_eye_l, src_l); g_eye_src_l = src_l; }
    if (src_r != g_eye_src_r) { lv_img_set_src(g_eye_r, src_r); g_eye_src_r = src_r; }

    const uint32_t glow_hex = glow_col.full;
    const uint32_t eye_hex  = eye_col.full;
    if (view_changed || glow_hex != s_last_glow_hex || glow_opa != s_last_glow_opa) {
        recolor_img(g_eye_glow_l, glow_col, glow_opa);
        recolor_img(g_eye_glow_r, glow_col, glow_opa);
        s_last_glow_hex = glow_hex;
        s_last_glow_opa = glow_opa;
    }
    if (view_changed || eye_hex != s_last_eye_hex) {
        recolor_img(g_eye_l, eye_col, LV_OPA_COVER);
        recolor_img(g_eye_r, eye_col, LV_OPA_COVER);
        s_last_eye_hex = eye_hex;
    }
    if (view_changed || gx != s_last_gx || gy_l != s_last_gyl || gy_r != s_last_gyr) {
        lv_obj_align(g_eye_glow_l, LV_ALIGN_CENTER, static_cast<int16_t>(-31 + gx), gy_l);
        lv_obj_align(g_eye_glow_r, LV_ALIGN_CENTER, static_cast<int16_t>( 31 + gx), gy_r);
        lv_obj_align(g_eye_l,      LV_ALIGN_CENTER, static_cast<int16_t>(-31 + gx), gy_l);
        lv_obj_align(g_eye_r,      LV_ALIGN_CENTER, static_cast<int16_t>( 31 + gx), gy_r);
        s_last_gx = gx; s_last_gyl = gy_l; s_last_gyr = gy_r;
    }

    // Show status label for non-idle states so plain Standby stays ultra-clean
    const bool plain_idle = (state.has_data && !is_stale && !is_err && !is_done && !is_paused &&
                             (state.activity[0] == '\0'));
    set_hidden(g_face_status, plain_idle);
    if (!plain_idle) {
        static uint8_t s_st_col = 255;
        const uint8_t st_col = is_stale ? 1 : (is_err ? 2 : (is_done ? 3 : 0));
        const char *lbl = friendly_state_label(state, is_stale, now_ms, buf, sizeof(buf));
        set_label_if_changed(g_face_status, lbl);
        if (view_changed || st_col != s_st_col) {
            lv_obj_set_style_text_color(g_face_status, is_stale ? g_col_warn_txt : (is_err ? g_col_err_txt : (is_done ? g_col_ok_txt : g_col_muted)), 0);
            s_st_col = st_col;
        }
    }

    if (!state.has_data) {
        set_label_if_changed(g_face_temps, "USB 115200");
    } else if (state.has_chamber) {
        snprintf(buf, sizeof(buf), "N %.0f\xC2\xB0  B %.0f\xC2\xB0  C %.0f\xC2\xB0",
                 state.nozzle_temp, state.bed_temp, state.chamber_temp);
        set_label_if_changed(g_face_temps, buf);
    } else {
        snprintf(buf, sizeof(buf), "N %.0f\xC2\xB0   B %.0f\xC2\xB0", state.nozzle_temp, state.bed_temp);
        set_label_if_changed(g_face_temps, buf);
    }
    static uint8_t s_ft_stale = 255;
    const uint8_t ft_stale = is_stale ? 1 : 0;
    if (view_changed || ft_stale != s_ft_stale) {
        lv_obj_set_style_text_opa(g_face_temps, is_stale ? LV_OPA_50 : LV_OPA_COVER, 0);
        s_ft_stale = ft_stale;
    }
}

void update_page5(const TelemetryState &state, uint32_t now_ms, bool is_stale) {
    char buf[36];
    static uint8_t s_p5_stale = 255;
    static int8_t  s_p5_edir  = 2;
    const uint8_t cur_stale = (is_stale || !state.has_data) ? 1 : 0;
    const lv_opa_t opa = cur_stale ? LV_OPA_50 : LV_OPA_COVER;

    set_label_if_changed(g_p2_badge, friendly_state_label(state, is_stale, now_ms, buf, sizeof(buf)));
    if (cur_stale != s_p5_stale) {
        lv_obj_set_style_bg_color(g_p2_badge_bg, is_stale ? COL_AMBER_DK : g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_p2_badge_bg, is_stale ? COL_AMBER : g_col_divider, 0);
        lv_obj_set_style_text_color(g_p2_badge, is_stale ? g_col_warn_txt : g_col_text, 0);
        lv_obj_set_style_arc_color(g_p2_arc, is_stale ? COL_AMBER : g_col_accent, LV_PART_INDICATOR);
        lv_obj_set_style_text_opa(g_p2_noz_val, opa, 0);
        lv_obj_set_style_text_opa(g_p2_bed_val, opa, 0);
        lv_obj_set_style_text_opa(g_p2_spd_val, opa, 0);
        lv_obj_set_style_text_opa(g_p2_ext_val, opa, 0);
        lv_obj_set_style_text_opa(g_p2_acc, opa, 0);
        lv_obj_set_style_text_color(g_p2_bottom, is_stale ? g_col_warn_txt : g_col_accent, 0);
        s_p5_stale = cur_stale;
    }

    if (!state.has_data) {
        set_arc_if_changed(g_p2_arc, 0);
        set_label_if_changed(g_p2_bottom, "USB 115200");
        return;
    }

    set_arc_if_changed(g_p2_arc, static_cast<int32_t>(lroundf(state.progress * 1000.0f)));

    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.nozzle_temp);
    set_label_if_changed(g_p2_noz_val, buf);
    if (state.nozzle_target > 0.5f) snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", state.nozzle_target);
    else snprintf(buf, sizeof(buf), "OFF");
    set_label_if_changed(g_p2_noz_tgt, buf);

    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.bed_temp);
    set_label_if_changed(g_p2_bed_val, buf);
    if (state.bed_target > 0.5f) snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", state.bed_target);
    else snprintf(buf, sizeof(buf), "OFF");
    set_label_if_changed(g_p2_bed_tgt, buf);

    snprintf(buf, sizeof(buf), "%.0f", fabsf(state.live_velocity));
    set_label_if_changed(g_p2_spd_val, buf);

    int8_t edir = 0;
    if (state.live_extruder_vel > 0.05f) {
        snprintf(buf, sizeof(buf), "+%.1f", state.live_extruder_vel);
        edir = 1;
    } else if (state.live_extruder_vel < -0.05f) {
        snprintf(buf, sizeof(buf), "%.1f", state.live_extruder_vel);
        edir = -1;
    } else {
        snprintf(buf, sizeof(buf), "0.0");
    }
    if (edir != s_p5_edir) {
        lv_obj_set_style_text_color(g_p2_ext_val, edir > 0 ? g_col_ok_txt : (edir < 0 ? COL_RETRACT : g_col_muted), 0);
        s_p5_edir = edir;
    }
    set_label_if_changed(g_p2_ext_val, buf);

    if (state.has_chamber && state.fan_pct >= 0) {
        snprintf(buf, sizeof(buf), "CHM %.0f\xC2\xB0  FAN %d%%", state.chamber_temp, static_cast<int>(state.fan_pct));
    } else if (state.has_chamber) {
        if (state.chamber_target > 0.5f) {
            snprintf(buf, sizeof(buf), "CHM %.0f/%.0f\xC2\xB0  A %.0f", state.chamber_temp, state.chamber_target, state.max_accel);
        } else {
            snprintf(buf, sizeof(buf), "CHM %.0f\xC2\xB0  ACC %.0f", state.chamber_temp, state.max_accel);
        }
    } else if (state.fan_pct >= 0) {
        snprintf(buf, sizeof(buf), "FAN %d%%  ACC %.0f", static_cast<int>(state.fan_pct), state.max_accel);
    } else {
        snprintf(buf, sizeof(buf), "ACC %.0f mm/s2", state.max_accel);
    }
    set_label_if_changed(g_p2_acc, buf);
    lv_obj_set_style_text_opa(g_p2_acc, opa, 0);

    if (is_stale) {
        set_label_if_changed(g_p2_bottom, "NO SIGNAL");
        lv_obj_set_style_text_color(g_p2_bottom, g_col_warn_txt, 0);
    } else {
        snprintf(buf, sizeof(buf), "%.1f%%   %.1fm", state.progress * 100.0f, state.filament_used / 1000.0f);
        set_label_if_changed(g_p2_bottom, buf);
        lv_obj_set_style_text_color(g_p2_bottom, g_col_accent, 0);
    }
}

}  // namespace

void ui_stop_gif() {
    if (g_gif_obj) {
        lv_obj_del(g_gif_obj);
        g_gif_obj = nullptr;
    }
    g_active_gif[0] = '\0';
    gif_manager_unload();
}

void ui_apply_config(const DeviceConfig &cfg) {
    compute_palette(cfg);

    lv_obj_t *scr = lv_scr_act();
    if (scr) lv_obj_set_style_bg_color(scr, g_col_bg, 0);

    if (g_p0_scale) {
        lv_meter_set_scale_ticks(g_p0_meter, g_p0_scale, 61, 1, 5, g_col_tick);
        lv_meter_set_scale_major_ticks(g_p0_meter, g_p0_scale, 5, 2, 8, g_col_tick, 0);
    }
    if (g_p0_arc) {
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
    }

    recolor_img(g_visor_fill, g_col_visor_fill);
    recolor_img(g_visor_rim,  g_col_visor_rim);
    if (g_face_status) lv_obj_set_style_text_color(g_face_status, g_col_muted, 0);
    if (g_face_temp_bg) {
        lv_obj_set_style_bg_color(g_face_temp_bg, g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_face_temp_bg, g_col_divider, 0);
    }
    if (g_face_temps) lv_obj_set_style_text_color(g_face_temps, g_col_text, 0);

    if (g_heat_actual) lv_obj_set_style_text_color(g_heat_actual, g_col_text, 0);
    if (g_heat_title)  lv_obj_set_style_text_color(g_heat_title, g_col_muted, 0);
    if (g_heat_target) lv_obj_set_style_text_color(g_heat_target, g_col_muted, 0);

    if (g_print_file)  lv_obj_set_style_text_color(g_print_file, g_col_muted, 0);
    if (g_print_pct)   lv_obj_set_style_text_color(g_print_pct, g_col_text, 0);
    if (g_print_eta_bg) {
        lv_obj_set_style_bg_color(g_print_eta_bg, g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_print_eta_bg, g_col_divider, 0);
    }
    if (g_print_eta)  lv_obj_set_style_text_color(g_print_eta, g_col_text, 0);
    if (g_print_meta) lv_obj_set_style_text_color(g_print_meta, g_col_muted, 0);
    if (g_print_temps_bg) {
        lv_obj_set_style_bg_color(g_print_temps_bg, g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_print_temps_bg, g_col_divider, 0);
    }
    recolor_img(g_print_ico_noz, g_col_accent);
    recolor_img(g_print_ico_bed, g_col_bed);
    if (g_print_noz_lbl) lv_obj_set_style_text_color(g_print_noz_lbl, g_col_text, 0);
    if (g_print_bed_lbl) lv_obj_set_style_text_color(g_print_bed_lbl, g_col_text, 0);

    if (g_gif_temps_bg) {
        lv_obj_set_style_bg_color(g_gif_temps_bg, g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_gif_temps_bg, g_col_divider, 0);
    }
    if (g_gif_temps_lbl) lv_obj_set_style_text_color(g_gif_temps_lbl, g_col_text, 0);

    if (g_p2_arc)     lv_obj_set_style_arc_color(g_p2_arc, g_col_accent_dk, LV_PART_MAIN);
    recolor_img(g_p2_noz_ico, g_col_accent);
    recolor_img(g_p2_bed_ico, g_col_bed);
    if (g_p2_noz_hdr) lv_obj_set_style_text_color(g_p2_noz_hdr, g_col_muted, 0);
    if (g_p2_noz_val) lv_obj_set_style_text_color(g_p2_noz_val, g_col_text, 0);
    if (g_p2_noz_tgt) lv_obj_set_style_text_color(g_p2_noz_tgt, g_col_muted, 0);
    if (g_p2_bed_hdr) lv_obj_set_style_text_color(g_p2_bed_hdr, g_col_muted, 0);
    if (g_p2_bed_val) lv_obj_set_style_text_color(g_p2_bed_val, g_col_text, 0);
    if (g_p2_bed_tgt) lv_obj_set_style_text_color(g_p2_bed_tgt, g_col_muted, 0);
    if (g_p2_div)     lv_obj_set_style_bg_color(g_p2_div, g_col_divider, 0);
    if (g_p2_spd_hdr) lv_obj_set_style_text_color(g_p2_spd_hdr, g_col_muted, 0);
    if (g_p2_spd_val) lv_obj_set_style_text_color(g_p2_spd_val, g_col_text, 0);
    if (g_p2_ext_hdr) lv_obj_set_style_text_color(g_p2_ext_hdr, g_col_muted, 0);
    if (g_p2_acc)     lv_obj_set_style_text_color(g_p2_acc, g_col_muted, 0);
    if (g_p2_bottom)  lv_obj_set_style_text_color(g_p2_bottom, g_col_accent, 0);

    g_last_cfg = cfg;
    g_gif_arc_mode = 0;
    if (!cfg.use_gifs) ui_stop_gif();
    ui_menu_apply_config(cfg);
    refresh_page_visibility();
}

void ui_set_action_callback(UiActionCallback cb) {
    ui_menu_set_action_callback(cb);
}

void ui_set_config_callback(UiConfigChangedCallback cb) {
    ui_menu_set_config_callback(cb);
}

bool ui_has_overlay() {
    return ui_menu_has_overlay();
}

void ui_open_print_overlay(const TelemetryState &state, const DeviceConfig &cfg) {
    pause_gif_widget();
    ui_menu_open_print_overlay(state, cfg);
}

bool ui_close_overlay() {
    return ui_menu_close_overlay();
}

void ui_init(DeviceConfig *cfg) {
    g_last_cfg = *cfg;
    memset(&g_last_state, 0, sizeof(g_last_state));
    compute_palette(*cfg);

    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, g_col_bg, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    build_page0(scr);
    build_page5(scr);

    const int16_t dot_x[UI_PAGE_COUNT] = {-25, -15, -5, 5, 15, 25};
    for (uint8_t i = 0; i < UI_PAGE_COUNT; ++i) {
        lv_obj_t *d = lv_obj_create(scr);
        lv_obj_set_size(d, 4, 4);
        lv_obj_align(d, LV_ALIGN_BOTTOM_MID, dot_x[i], -14);
        lv_obj_set_style_radius(d, 2, 0);
        lv_obj_set_style_border_width(d, 0, 0);
        lv_obj_set_style_pad_all(d, 0, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        g_dots[i] = d;
    }

    ui_menu_init(scr, cfg);
    for (uint8_t i = 0; i < UI_PAGE_COUNT; ++i) {
        if (g_dots[i]) lv_obj_move_foreground(g_dots[i]);
    }

    g_toast_bg = lv_obj_create(scr);
    lv_obj_set_size(g_toast_bg, 152, 26);
    lv_obj_align(g_toast_bg, LV_ALIGN_CENTER, 0, -64);
    lv_obj_set_style_radius(g_toast_bg, 13, 0);
    lv_obj_set_style_border_width(g_toast_bg, 1, 0);
    lv_obj_set_style_border_color(g_toast_bg, COL_COMPLETE, 0);
    lv_obj_set_style_bg_color(g_toast_bg, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(g_toast_bg, LV_OPA_90, 0);
    lv_obj_set_style_pad_all(g_toast_bg, 0, 0);
    lv_obj_clear_flag(g_toast_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_toast_lbl = make_label(g_toast_bg, &lv_font_montserrat_12, lv_color_hex(0xFFFFFF), LV_ALIGN_CENTER, 0, 0, "");
    lv_obj_add_flag(g_toast_bg, LV_OBJ_FLAG_HIDDEN);

    g_page = cfg->default_page % UI_PAGE_COUNT;
    ui_apply_config(*cfg);
}

void ui_show_toast(const char *msg, bool ok, uint32_t now_ms) {
    if (!g_toast_bg || !g_toast_lbl || !msg || msg[0] == '\0') return;
    lv_label_set_text(g_toast_lbl, msg);
    lv_obj_set_style_border_color(g_toast_bg, ok ? COL_COMPLETE : COL_ERROR, 0);
    lv_obj_set_style_text_color(g_toast_lbl, ok ? lv_color_hex(0xFFFFFF) : COL_AMBER, 0);
    lv_obj_clear_flag(g_toast_bg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_toast_bg);
    g_toast_until = now_ms + 2600;
}

void ui_set_page(uint8_t page) {
    g_page = page % UI_PAGE_COUNT;
    refresh_page_visibility();
}

void ui_next_page(int8_t delta) {
    int next = static_cast<int>(g_page) + static_cast<int>(delta);
    while (next < 0) next += UI_PAGE_COUNT;
    g_page = static_cast<uint8_t>(next % UI_PAGE_COUNT);
    refresh_page_visibility();
}

uint8_t ui_get_page() {
    return g_page;
}

void ui_update(const TelemetryState &state, const DeviceConfig &cfg, uint32_t now_ms, bool is_stale) {
    g_last_state = state;
    g_last_cfg = cfg;
    const bool raw_complete = (!is_stale && state.has_data && strcmp(state.print_state, "complete") == 0);
    if (raw_complete) {
        if (!g_was_complete) {
            g_was_complete = true;
            g_complete_since_ms = now_ms;
        }
    } else if (state.has_data && !is_stale) {
        g_was_complete = false;
        g_complete_since_ms = 0;
    }
    if (g_toast_bg && g_toast_until != 0 && static_cast<int32_t>(now_ms - g_toast_until) >= 0) {
        lv_obj_add_flag(g_toast_bg, LV_OBJ_FLAG_HIDDEN);
        g_toast_until = 0;
    }
    if (gif_manager_is_uploading()) {
        if (ui_menu_has_overlay()) ui_menu_force_close_overlay();
        if (g_page != 0) ui_set_page(0);
    }
    ui_menu_update(g_page, state, cfg, is_stale);
    if (ui_menu_has_overlay()) return;
    if (g_page == 0) update_page0(state, cfg, now_ms, is_stale);
    else if (g_page == 5) update_page5(state, now_ms, is_stale);
}
