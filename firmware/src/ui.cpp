#include "ui.h"

#include <lvgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gif_manager.h"

namespace {

// Dynamic adaptive light/dark theme colors (populated from DeviceConfig)
bool       g_is_light = false;
lv_color_t g_col_bg;
lv_color_t g_col_text;
lv_color_t g_col_muted;
lv_color_t g_col_card_bg;
lv_color_t g_col_divider;
lv_color_t g_col_accent;
lv_color_t g_col_accent_dk;
lv_color_t g_col_value;
lv_color_t g_col_bed;
lv_color_t g_col_bed_dk;
lv_color_t g_col_eye;
lv_color_t g_col_ok_txt;
lv_color_t g_col_warn_txt;
lv_color_t g_col_err_txt;

const lv_color_t COL_COMPLETE    = lv_color_hex(0x22C55E);
const lv_color_t COL_COMPLETE_DK = lv_color_hex(0x0B2E19);
const lv_color_t COL_AMBER       = lv_color_hex(0xF59E0B);
const lv_color_t COL_AMBER_DK    = lv_color_hex(0x3B2306);
const lv_color_t COL_ERROR       = lv_color_hex(0xEF4444);
const lv_color_t COL_EXTRUDE     = lv_color_hex(0x4ADE80);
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

// Page containers
lv_obj_t *g_page0 = nullptr;
lv_obj_t *g_page1 = nullptr;
lv_obj_t *g_page2 = nullptr;
lv_obj_t *g_dots[UI_PAGE_COUNT] = {nullptr, nullptr, nullptr};

// --- Page 0 ---
lv_obj_t *g_p0_arc = nullptr;

// Subview A: Animated KNOMI Eyes
lv_obj_t *g_face_group  = nullptr;
lv_obj_t *g_eye_left    = nullptr;
lv_obj_t *g_eye_right   = nullptr;
lv_obj_t *g_lid_left    = nullptr;
lv_obj_t *g_lid_right   = nullptr;
lv_obj_t *g_face_status = nullptr;
lv_obj_t *g_face_temps  = nullptr;

// Subview B: Heating Gauge
lv_obj_t *g_heat_group  = nullptr;
lv_obj_t *g_heat_actual = nullptr;
lv_obj_t *g_heat_title  = nullptr;
lv_obj_t *g_heat_bar    = nullptr;
lv_obj_t *g_heat_target = nullptr;

// Subview C: Iconic Printing Screen (bezel-safe high-readability layout)
lv_obj_t *g_print_group   = nullptr;
lv_obj_t *g_print_file    = nullptr;
lv_obj_t *g_print_pct     = nullptr;
lv_obj_t *g_print_eta     = nullptr;
lv_obj_t *g_print_meta    = nullptr;
lv_obj_t *g_print_temps   = nullptr;

// Subview D: Live PSRAM GIF Player
lv_obj_t *g_gif_group      = nullptr;
lv_obj_t *g_gif_obj        = nullptr;
lv_obj_t *g_gif_stale_bg   = nullptr;
lv_obj_t *g_gif_stale_lbl  = nullptr;
lv_obj_t *g_gif_temps_bg   = nullptr;
lv_obj_t *g_gif_temps_lbl  = nullptr;
char      g_active_gif[24] = "";
bool      g_gif_was_stale  = false;

// --- Page 1: KNOMI Temp Cards ---
lv_obj_t *g_p1_arc       = nullptr;
lv_obj_t *g_p1_badge     = nullptr;
lv_obj_t *g_p1_noz_card  = nullptr;
lv_obj_t *g_p1_noz_hdr   = nullptr;
lv_obj_t *g_p1_noz_act   = nullptr;
lv_obj_t *g_p1_noz_bar   = nullptr;
lv_obj_t *g_p1_noz_tgt   = nullptr;
lv_obj_t *g_p1_bed_card  = nullptr;
lv_obj_t *g_p1_bed_hdr   = nullptr;
lv_obj_t *g_p1_bed_act   = nullptr;
lv_obj_t *g_p1_bed_bar   = nullptr;
lv_obj_t *g_p1_bed_tgt   = nullptr;
lv_obj_t *g_p1_footer    = nullptr;

// --- Page 2: Pro Telemetry ---
lv_obj_t *g_p2_arc       = nullptr;
lv_obj_t *g_p2_badge_bg  = nullptr;
lv_obj_t *g_p2_badge     = nullptr;
lv_obj_t *g_p2_noz_hdr   = nullptr;
lv_obj_t *g_p2_noz_val   = nullptr;
lv_obj_t *g_p2_noz_tgt   = nullptr;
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
uint32_t  g_toast_until  = 0;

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
    g_is_light      = is_light_hex(cfg.bg_hex);
    g_col_bg        = lv_color_hex(cfg.bg_hex);
    g_col_text      = g_is_light ? lv_color_hex(0x0F172A) : lv_color_hex(0xFFFFFF);
    g_col_muted     = g_is_light ? lv_color_hex(0x475569) : lv_color_hex(0x94A3B8);
    g_col_card_bg   = g_is_light ? lv_color_hex(0xE8EDF4) : ((cfg.bg_hex == 0x000000) ? lv_color_hex(0x181D29) : dim_hex(cfg.bg_hex, 0.75f));
    g_col_divider   = g_is_light ? lv_color_hex(0xCBD5E1) : lv_color_hex(0x2E2426);
    g_col_accent    = (g_is_light && is_light_hex(cfg.accent_hex)) ? dim_hex(cfg.accent_hex, 0.55f) : lv_color_hex(cfg.accent_hex);
    g_col_value     = (g_is_light && is_light_hex(cfg.value_hex))  ? dim_hex(cfg.value_hex,  0.52f) : lv_color_hex(cfg.value_hex);
    g_col_bed       = (g_is_light && is_light_hex(cfg.bed_hex))    ? dim_hex(cfg.bed_hex,    0.55f) : lv_color_hex(cfg.bed_hex);
    g_col_accent_dk = g_is_light ? lv_color_hex(0xD5DCE6) : dim_hex(cfg.accent_hex, 0.25f);
    g_col_bed_dk    = g_is_light ? lv_color_hex(0xCFE0EE) : dim_hex(cfg.bed_hex, 0.25f);
    g_col_eye       = g_is_light ? g_col_accent : lv_color_hex(0xFFE7C2);
    g_col_ok_txt    = g_is_light ? lv_color_hex(0x15803D) : lv_color_hex(0x2ECC71);
    g_col_warn_txt  = g_is_light ? lv_color_hex(0xB45309) : lv_color_hex(0xFF9F1C);
    g_col_err_txt   = g_is_light ? lv_color_hex(0xB91C1C) : lv_color_hex(0xFF4757);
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

lv_obj_t *make_vbar(lv_obj_t *parent, int16_t w, int16_t h, int16_t x, int16_t y, lv_color_t ind_col) {
    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_size(bar, w, h);
    lv_obj_align(bar, LV_ALIGN_CENTER, x, y);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(bar, w / 2, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, w / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x241B1C), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, ind_col, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    return bar;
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

void refresh_page_visibility() {
    set_hidden(g_page0, g_page != 0);
    set_hidden(g_page1, g_page != 1);
    set_hidden(g_page2, g_page != 2);

    if (g_page != 0) {
        ui_stop_gif();
    }

    for (uint8_t i = 0; i < UI_PAGE_COUNT; ++i) {
        if (!g_dots[i]) continue;
        lv_obj_set_style_bg_color(g_dots[i], (i == g_page) ? g_col_accent : g_col_divider, 0);
        lv_obj_set_size(g_dots[i], (i == g_page) ? 10 : 5, 5);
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

// Resolves which installed LittleFS GIF slot (if any) matches the current printer state
const char *resolve_gif_slot(const TelemetryState &state, const DeviceConfig &cfg, bool is_stale) {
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
    // Priority 1: Explicit _KNOMI_STATUS activities (stock KNOMI order)
    if (strcmp(state.activity, "homing") == 0 && gif_manager_has_slot("homing"))   return "homing";
    if (strcmp(state.activity, "probing") == 0 && gif_manager_has_slot("probing")) return "probing";
    if (strcmp(state.activity, "qgling") == 0 && gif_manager_has_slot("qgling"))   return "qgling";

    // Priority 2: Error / Shutdown
    if (strcmp(state.klipper_state, "shutdown") == 0 ||
        strcmp(state.klipper_state, "error") == 0 ||
        strcmp(state.print_state, "error") == 0 ||
        strcmp(state.print_state, "offline") == 0) {
        return gif_manager_has_slot("error") ? "error" : nullptr;
    }

    // Priority 3: Active heating (optional custom GIF; otherwise uses KNOMI vector heating gauge)
    if (is_heating_nozzle(state) && !(strcmp(state.print_state, "printing") == 0 && state.progress > 0.01f)) {
        return gif_manager_has_slot("heating_nozzle") ? "heating_nozzle" : nullptr;
    }
    if (is_heating_bed(state) && !(strcmp(state.print_state, "printing") == 0 && state.progress > 0.01f)) {
        return gif_manager_has_slot("heating_bed") ? "heating_bed" : nullptr;
    }

    // Priority 4: Printing (opt-in via cfg.print_gif; default keeps iconic 360° % gauge)
    if (strcmp(state.print_state, "printing") == 0) {
        if (cfg.print_gif) {
            if (gif_manager_has_slot("printing")) return "printing";
            if (gif_manager_has_slot("print"))    return "print";
        }
        return nullptr;
    }

    // Priority 5: Paused / Complete
    if (strcmp(state.print_state, "paused") == 0) {
        return gif_manager_has_slot("paused") ? "paused" : nullptr;
    }
    if (strcmp(state.print_state, "complete") == 0) {
        if (gif_manager_has_slot("printed"))  return "printed";
        if (gif_manager_has_slot("print_ok")) return "print_ok";
        return nullptr;
    }

    // Priority 6: Standby / Ready / Cancelled
    if (gif_manager_has_slot("standby")) return "standby";
    if (gif_manager_has_slot("voron"))   return "voron";
    return nullptr;
}

bool ensure_gif_playing(const char *slot) {
    const uint32_t rev = gif_manager_revision();
    if (g_gif_obj && strcmp(g_active_gif, slot) == 0 && g_seen_gif_rev == rev) {
        return true;
    }

    // Delete existing LVGL GIF widget BEFORE freeing PSRAM buffer
    ui_stop_gif();

    const lv_img_dsc_t *dsc = gif_manager_load_slot(slot);
    if (!dsc) {
        return false;
    }

    g_gif_obj = lv_gif_create(g_gif_group);
    lv_gif_set_src(g_gif_obj, dsc);
    // Guard against LVGL gifdec failing to open the GIF (prevents blank screen!)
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

AutoView select_auto_view(const TelemetryState &state, const DeviceConfig &cfg, bool is_stale, const char *&out_gif_slot) {
    out_gif_slot = nullptr;
    if (gif_manager_is_uploading()) {
        return AutoView::Uploading;
    }
    out_gif_slot = resolve_gif_slot(state, cfg, is_stale);
    if (out_gif_slot != nullptr) {
        return AutoView::Gif;
    }
    if (!state.has_data || is_stale) {
        return AutoView::Face;
    }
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
    if (strcmp(state.print_state, "printing") == 0) {
        return AutoView::Printing;
    }
    return AutoView::Face;
}

void build_page0(lv_obj_t *scr) {
    g_page0 = make_layer(scr);

    g_p0_arc = lv_arc_create(g_page0);
    lv_obj_set_size(g_p0_arc, 214, 214);
    lv_obj_center(g_p0_arc);
    lv_arc_set_rotation(g_p0_arc, 270);
    lv_arc_set_bg_angles(g_p0_arc, 0, 360);
    lv_arc_set_range(g_p0_arc, 0, 1000);
    lv_arc_set_value(g_p0_arc, 1000);
    lv_obj_remove_style(g_p0_arc, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(g_p0_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(g_p0_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_p0_arc, 14, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_p0_arc, true, LV_PART_INDICATOR);

    // Subview A: Eyes
    g_face_group = make_layer(g_page0);
    auto make_eye = [](lv_obj_t *parent, int16_t x) -> lv_obj_t * {
        lv_obj_t *e = lv_obj_create(parent);
        lv_obj_set_size(e, 34, 52);
        lv_obj_align(e, LV_ALIGN_CENTER, x, -12);
        lv_obj_set_style_radius(e, 17, 0);
        lv_obj_set_style_bg_color(e, g_col_eye, 0);
        lv_obj_set_style_bg_opa(e, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(e, 0, 0);
        lv_obj_set_style_pad_all(e, 0, 0);
        lv_obj_clear_flag(e, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        return e;
    };
    auto make_lid = [](lv_obj_t *parent, int16_t x) -> lv_obj_t * {
        lv_obj_t *l = lv_obj_create(parent);
        lv_obj_set_size(l, 40, 2);
        lv_obj_align(l, LV_ALIGN_CENTER, x, -38);
        lv_obj_set_style_radius(l, 0, 0);
        lv_obj_set_style_bg_color(l, g_col_bg, 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(l, 0, 0);
        lv_obj_set_style_pad_all(l, 0, 0);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        return l;
    };
    g_eye_left    = make_eye(g_face_group, -32);
    g_eye_right   = make_eye(g_face_group,  32);
    g_lid_left    = make_lid(g_face_group, -32);
    g_lid_right   = make_lid(g_face_group,  32);
    g_face_status = make_label(g_face_group, &lv_font_montserrat_16, g_col_value, LV_ALIGN_CENTER, 0, 38, "NO LINK");
    g_face_temps  = make_label(g_face_group, &lv_font_montserrat_14, g_col_muted, LV_ALIGN_CENTER, 0, 60, "USB 115200");

    // Subview B: Heating
    g_heat_group  = make_layer(g_page0);
    g_heat_actual = make_label(g_heat_group, &lv_font_montserrat_32, g_col_value, LV_ALIGN_TOP_MID,    0,  34, "0\xC2\xB0");
    g_heat_title  = make_label(g_heat_group, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER,     0, -24, "HEATING NOZZLE");
    g_heat_bar    = lv_bar_create(g_heat_group);
    lv_obj_set_size(g_heat_bar, 134, 24);
    lv_obj_align(g_heat_bar, LV_ALIGN_CENTER, 0, 8);
    lv_bar_set_range(g_heat_bar, 0, 100);
    lv_obj_set_style_radius(g_heat_bar, 12, LV_PART_MAIN);
    lv_obj_set_style_radius(g_heat_bar, 12, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_heat_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_heat_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(g_heat_bar, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    g_heat_target = make_label(g_heat_group, &lv_font_montserrat_24, g_col_text, LV_ALIGN_BOTTOM_MID, 0, -40, "/ 220\xC2\xB0");

    // Subview C: Printing (bezel-safe BTT circular print layout)
    g_print_group = make_layer(g_page0);
    g_print_file  = make_label(g_print_group, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID,    0,  34, "PRINTING");
    g_print_pct   = make_label(g_print_group, &lv_font_montserrat_48, g_col_value, LV_ALIGN_TOP_MID,    0,  48, "0%");
    g_print_eta   = make_label(g_print_group, &lv_font_montserrat_16, g_col_text,  LV_ALIGN_CENTER,     0,  10, "--");
    g_print_meta  = make_label(g_print_group, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_CENTER,     0,  34, "FAN --");
    g_print_temps = make_label(g_print_group, &lv_font_montserrat_14, g_col_text,  LV_ALIGN_BOTTOM_MID, 0, -38, "N 215\xC2\xB0  B 60\xC2\xB0");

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
    lv_obj_set_size(g_gif_temps_bg, 146, 22);
    lv_obj_align(g_gif_temps_bg, LV_ALIGN_BOTTOM_MID, 0, -28);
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

void build_page1(lv_obj_t *scr) {
    g_page1 = make_layer(scr);

    g_p1_arc = lv_arc_create(g_page1);
    lv_obj_set_size(g_p1_arc, 214, 214);
    lv_obj_center(g_p1_arc);
    lv_arc_set_rotation(g_p1_arc, 270);
    lv_arc_set_bg_angles(g_p1_arc, 0, 360);
    lv_arc_set_range(g_p1_arc, 0, 1000);
    lv_arc_set_value(g_p1_arc, 0);
    lv_obj_remove_style(g_p1_arc, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(g_p1_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(g_p1_arc, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_p1_arc, 6, LV_PART_INDICATOR);

    g_p1_badge = make_label(g_page1, &lv_font_montserrat_14, g_col_value, LV_ALIGN_TOP_MID, 0, 30, "TEMPS");

    auto make_temp_card = [](lv_obj_t *parent, int16_t x, const char *title, lv_color_t accent,
                             lv_obj_t **out_hdr, lv_obj_t **out_act, lv_obj_t **out_bar, lv_obj_t **out_tgt) -> lv_obj_t * {
        lv_obj_t *card = lv_obj_create(parent);
        lv_obj_set_size(card, 78, 104);
        lv_obj_align(card, LV_ALIGN_CENTER, x, -2);
        lv_obj_set_style_radius(card, 22, 0);
        lv_obj_set_style_bg_color(card, g_col_card_bg, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(card, accent, 0);
        lv_obj_set_style_border_width(card, 2, 0);
        lv_obj_set_style_pad_all(card, 0, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        *out_hdr = make_label(card, &lv_font_montserrat_12, accent, LV_ALIGN_TOP_MID, 0, 8, title);
        *out_act = make_label(card, &lv_font_montserrat_24, g_col_value, LV_ALIGN_TOP_MID, 0, 26, "--");

        lv_obj_t *bar = lv_bar_create(card);
        lv_obj_set_size(bar, 56, 8);
        lv_obj_align(bar, LV_ALIGN_CENTER, 0, 12);
        lv_bar_set_range(bar, 0, 100);
        lv_obj_set_style_radius(bar, 4, LV_PART_MAIN);
        lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(bar, g_col_divider, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, accent, LV_PART_INDICATOR);
        *out_bar = bar;

        *out_tgt = make_label(card, &lv_font_montserrat_14, g_col_text, LV_ALIGN_BOTTOM_MID, 0, -8, "OFF");
        return card;
    };

    g_p1_noz_card = make_temp_card(g_page1, -43, "NOZZLE", g_col_accent, &g_p1_noz_hdr, &g_p1_noz_act, &g_p1_noz_bar, &g_p1_noz_tgt);
    g_p1_bed_card = make_temp_card(g_page1,  43, "BED",    g_col_bed,    &g_p1_bed_hdr, &g_p1_bed_act, &g_p1_bed_bar, &g_p1_bed_tgt);

    g_p1_footer = make_label(g_page1, &lv_font_montserrat_14, g_col_muted, LV_ALIGN_BOTTOM_MID, 0, -34, "STANDBY");
}

void build_page2(lv_obj_t *scr) {
    g_page2 = make_layer(scr);

    g_p2_arc = lv_arc_create(g_page2);
    lv_obj_set_size(g_p2_arc, 214, 214);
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

    g_p2_badge_bg = lv_obj_create(g_page2);
    lv_obj_set_size(g_p2_badge_bg, 106, 22);
    lv_obj_align(g_p2_badge_bg, LV_ALIGN_TOP_MID, 0, 28);
    lv_obj_set_style_radius(g_p2_badge_bg, 11, 0);
    lv_obj_set_style_border_width(g_p2_badge_bg, 0, 0);
    lv_obj_set_style_pad_all(g_p2_badge_bg, 0, 0);
    lv_obj_set_style_bg_opa(g_p2_badge_bg, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_p2_badge_bg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_p2_badge = make_label(g_p2_badge_bg, &lv_font_montserrat_12, g_col_value, LV_ALIGN_CENTER, 0, 0, "NO LINK");

    g_p2_noz_hdr = make_label(g_page2, &lv_font_montserrat_12, g_col_accent, LV_ALIGN_TOP_MID, -42, 56, "NOZZLE");
    g_p2_noz_val = make_label(g_page2, &lv_font_montserrat_24, g_col_value,  LV_ALIGN_TOP_MID, -42, 70, "--");
    g_p2_noz_tgt = make_label(g_page2, &lv_font_montserrat_12, g_col_muted,  LV_ALIGN_TOP_MID, -42, 95, "OFF");

    g_p2_bed_hdr = make_label(g_page2, &lv_font_montserrat_12, g_col_bed,    LV_ALIGN_TOP_MID,  42, 56, "BED");
    g_p2_bed_val = make_label(g_page2, &lv_font_montserrat_24, g_col_value,  LV_ALIGN_TOP_MID,  42, 70, "--");
    g_p2_bed_tgt = make_label(g_page2, &lv_font_montserrat_12, g_col_muted,  LV_ALIGN_TOP_MID,  42, 95, "OFF");

    g_p2_div = lv_obj_create(g_page2);
    lv_obj_set_size(g_p2_div, 148, 1);
    lv_obj_align(g_p2_div, LV_ALIGN_TOP_MID, 0, 114);
    lv_obj_set_style_bg_color(g_p2_div, g_col_divider, 0);
    lv_obj_set_style_bg_opa(g_p2_div, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_p2_div, 0, 0);

    g_p2_spd_hdr = make_label(g_page2, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID, -42, 120, "SPEED");
    g_p2_spd_val = make_label(g_page2, &lv_font_montserrat_20, g_col_text,  LV_ALIGN_TOP_MID, -42, 136, "--");

    g_p2_ext_hdr = make_label(g_page2, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID,  42, 120, "EXTRUDE");
    g_p2_ext_val = make_label(g_page2, &lv_font_montserrat_20, g_col_text,  LV_ALIGN_TOP_MID,  42, 136, "--");

    g_p2_acc    = make_label(g_page2, &lv_font_montserrat_12, g_col_muted, LV_ALIGN_TOP_MID,    0, 164, "ACC --");
    g_p2_bottom = make_label(g_page2, &lv_font_montserrat_14, g_col_value, LV_ALIGN_BOTTOM_MID, 0, -34, "0.0%");
}

void update_page0(const TelemetryState &state, const DeviceConfig &cfg, uint32_t now_ms, bool is_stale) {
    static AutoView s_last_view = AutoView::Face;
    char buf[40];
    const char *gif_slot = nullptr;
    AutoView view = select_auto_view(state, cfg, is_stale, gif_slot);

    if (view == AutoView::Gif && gif_slot != nullptr) {
        if (!ensure_gif_playing(gif_slot)) {
            // Fall back cleanly if GIF failed to decode/load
            view = AutoView::Face;
        }
    }
    if (view != AutoView::Gif) {
        ui_stop_gif();
    }

    const bool view_changed = (view != s_last_view);
    s_last_view = view;

    set_hidden(g_face_group,  view != AutoView::Face);
    set_hidden(g_heat_group,  view != AutoView::Heating && view != AutoView::Uploading);
    set_hidden(g_print_group, view != AutoView::Printing);
    set_hidden(g_gif_group,   view != AutoView::Gif);
    set_hidden(g_p0_arc,      view == AutoView::Gif && !(strcmp(state.print_state, "printing") == 0));

    if (view == AutoView::Uploading) {
        uint32_t done = 0, total = 1;
        char slot_name[24] = "";
        gif_manager_upload_progress(done, total, slot_name, sizeof(slot_name));
        const float ratio = (total > 0) ? fminf(1.0f, static_cast<float>(done) / static_cast<float>(total)) : 0.0f;
        const int pct = static_cast<int>(lroundf(ratio * 100.0f));

        if (view_changed) {
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
            lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
            lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(g_heat_bar, g_col_accent_dk, LV_PART_MAIN);
            lv_obj_set_style_bg_color(g_heat_bar, g_col_accent, LV_PART_INDICATOR);
            lv_obj_set_style_bg_grad_color(g_heat_bar, g_col_value, LV_PART_INDICATOR);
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
        if (strcmp(state.print_state, "printing") == 0) {
            const int32_t arc_val = static_cast<int32_t>(lroundf(state.progress * 1000.0f));
            set_arc_if_changed(g_p0_arc, arc_val);
            lv_obj_move_foreground(g_p0_arc);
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
        const bool show_temps = cfg.gif_temps && state.has_data &&
            (strcmp(g_active_gif, "standby") == 0 || strcmp(g_active_gif, "voron") == 0);
        set_hidden(g_gif_temps_bg, !show_temps);
        if (show_temps) {
            if (state.has_chamber) {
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
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
        set_arc_if_changed(g_p0_arc, static_cast<int32_t>(lroundf(state.progress * 1000.0f)));

        if (state.filename[0] != '\0') {
            char fbuf[18];
            strncpy(fbuf, state.filename, 16);
            fbuf[16] = '\0';
            set_label_if_changed(g_print_file, fbuf);
        } else {
            set_label_if_changed(g_print_file, "PRINTING");
        }

        snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(lroundf(state.progress * 100.0f)));
        set_label_if_changed(g_print_pct, buf);

        if (state.remaining_sec > 0) {
            const unsigned long h = state.remaining_sec / 3600UL;
            const unsigned long m = (state.remaining_sec % 3600UL) / 60UL;
            if (h > 0) snprintf(buf, sizeof(buf), "ETA %luh %02lum", h, m);
            else snprintf(buf, sizeof(buf), "ETA %lum", m > 0 ? m : 1UL);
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
            snprintf(buf, sizeof(buf), "L %u/%u   FAN %d%%",
                     static_cast<unsigned>(state.layer_cur),
                     static_cast<unsigned>(state.layer_tot),
                     static_cast<int>(state.fan_pct));
        } else if (state.layer_tot > 0) {
            snprintf(buf, sizeof(buf), "LAYER %u / %u",
                     static_cast<unsigned>(state.layer_cur),
                     static_cast<unsigned>(state.layer_tot));
        } else if (state.fan_pct >= 0) {
            snprintf(buf, sizeof(buf), "%.0f mm/s   FAN %d%%",
                     fabsf(state.live_velocity),
                     static_cast<int>(state.fan_pct));
        } else {
            snprintf(buf, sizeof(buf), "%.0f mm/s", fabsf(state.live_velocity));
        }
        set_label_if_changed(g_print_meta, buf);

        snprintf(buf, sizeof(buf), "N %.0f\xC2\xB0   B %.0f\xC2\xB0", state.nozzle_temp, state.bed_temp);
        set_label_if_changed(g_print_temps, buf);
        return;
    }

    if (view == AutoView::Heating) {
        const bool nozzle = is_heating_nozzle(state);
        const float actual = nozzle ? state.nozzle_temp : state.bed_temp;
        const float target = nozzle ? state.nozzle_target : state.bed_target;
        const float ratio = (target > 1.0f) ? fmaxf(0.0f, fminf(1.0f, actual / target)) : 0.0f;

        const lv_color_t heat_col = nozzle ? g_col_accent : g_col_bed;
        const lv_color_t heat_dk  = nozzle ? g_col_accent_dk : g_col_bed_dk;
        lv_obj_set_style_arc_color(g_p0_arc, heat_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, heat_col, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
        set_arc_if_changed(g_p0_arc, static_cast<int32_t>(lroundf(ratio * 1000.0f)));

        lv_obj_set_style_bg_color(g_heat_bar, heat_dk, LV_PART_MAIN);
        lv_obj_set_style_bg_color(g_heat_bar, heat_col, LV_PART_INDICATOR);
        lv_obj_set_style_bg_grad_color(g_heat_bar, g_col_value, LV_PART_INDICATOR);
        set_bar_if_changed(g_heat_bar, static_cast<int32_t>(lroundf(ratio * 100.0f)));

        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", actual);
        set_label_if_changed(g_heat_actual, buf);
        set_label_if_changed(g_heat_title, nozzle ? "HEATING NOZZLE" : "HEATING BED");
        snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", target);
        set_label_if_changed(g_heat_target, buf);
        return;
    }

    // Animated Vector Eyes
    const bool is_err = (!is_stale && state.has_data &&
                         (strcmp(state.klipper_state, "shutdown") == 0 ||
                          strcmp(state.klipper_state, "error") == 0 ||
                          strcmp(state.print_state, "error") == 0 ||
                          strcmp(state.print_state, "offline") == 0));
    const bool is_done   = (!is_stale && state.has_data && strcmp(state.print_state, "complete") == 0);
    const bool is_paused = (!is_stale && state.has_data && strcmp(state.print_state, "paused") == 0);

    const float pulse = 0.65f + 0.35f * sinf(static_cast<float>(now_ms) * 0.0024f);
    const lv_opa_t ring_opa = static_cast<lv_opa_t>(lroundf(pulse * 255.0f));

    if (is_stale || !state.has_data) {
        lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER_DK, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_50, LV_PART_INDICATOR);
        lv_arc_set_value(g_p0_arc, 1000);
    } else if (is_err) {
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, COL_ERROR, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(g_p0_arc, ring_opa, LV_PART_INDICATOR);
        lv_arc_set_value(g_p0_arc, 1000);
    } else if (is_done) {
        lv_obj_set_style_arc_color(g_p0_arc, COL_COMPLETE_DK, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, COL_COMPLETE, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(g_p0_arc, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_arc_set_value(g_p0_arc, 1000);
    } else if (is_paused) {
        lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER_DK, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, COL_AMBER, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(g_p0_arc, ring_opa, LV_PART_INDICATOR);
        lv_arc_set_value(g_p0_arc, static_cast<int32_t>(lroundf(state.progress * 1000.0f)));
    } else {
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(g_p0_arc, ring_opa, LV_PART_INDICATOR);
        lv_arc_set_value(g_p0_arc, 1000);
    }

    const uint32_t glance_phase = (now_ms / 1800U) % 5U;
    int16_t gaze_x = 0;
    int16_t gaze_y = -14;
    if (!is_stale && !is_err && !is_paused) {
        if (glance_phase == 1) gaze_x = -8;
        else if (glance_phase == 3) gaze_x = 8;
    }

    const uint32_t blink_mod = now_ms % 4200U;
    int16_t eye_h = 50;
    int16_t eye_w = 32;
    int16_t lid_h = 0;
    lv_color_t eye_col = g_col_eye;

    if (is_stale || !state.has_data) {
        eye_col = g_col_warn_txt;
        eye_h = 18;
        eye_w = 34;
    } else if (is_err) {
        eye_col = g_col_err_txt;
        eye_h = 22;
        eye_w = 36;
    } else if (is_paused) {
        eye_col = g_col_warn_txt;
        eye_h = 24;
        lid_h = 10;
    } else if (is_done) {
        eye_col = g_col_ok_txt;
        eye_h = 40;
        gaze_y = static_cast<int16_t>(-16 + lroundf(3.0f * sinf(static_cast<float>(now_ms) * 0.006f)));
    } else if (blink_mod > 4020U && blink_mod < 4160U) {
        eye_h = 6;
    }

    lv_obj_set_size(g_eye_left,  eye_w, eye_h);
    lv_obj_set_size(g_eye_right, eye_w, eye_h);
    lv_obj_set_style_radius(g_eye_left,  eye_h / 2, 0);
    lv_obj_set_style_radius(g_eye_right, eye_h / 2, 0);
    lv_obj_set_style_bg_color(g_eye_left,  eye_col, 0);
    lv_obj_set_style_bg_color(g_eye_right, eye_col, 0);
    lv_obj_align(g_eye_left,  LV_ALIGN_CENTER, static_cast<int16_t>(-32 + gaze_x), gaze_y);
    lv_obj_align(g_eye_right, LV_ALIGN_CENTER, static_cast<int16_t>( 32 + gaze_x), gaze_y);

    set_hidden(g_lid_left,  lid_h == 0);
    set_hidden(g_lid_right, lid_h == 0);
    if (lid_h > 0) {
        lv_obj_set_size(g_lid_left,  eye_w + 6, lid_h);
        lv_obj_set_size(g_lid_right, eye_w + 6, lid_h);
        lv_obj_align(g_lid_left,  LV_ALIGN_CENTER, static_cast<int16_t>(-32 + gaze_x), static_cast<int16_t>(gaze_y - eye_h / 2 + lid_h / 2));
        lv_obj_align(g_lid_right, LV_ALIGN_CENTER, static_cast<int16_t>( 32 + gaze_x), static_cast<int16_t>(gaze_y - eye_h / 2 + lid_h / 2));
    }

    const char *lbl = friendly_state_label(state, is_stale, now_ms, buf, sizeof(buf));
    lv_label_set_text(g_face_status, lbl);
    lv_obj_set_style_text_color(g_face_status, is_stale ? g_col_warn_txt : (is_err ? g_col_err_txt : (is_done ? g_col_ok_txt : g_col_value)), 0);

    if (!state.has_data) {
        lv_label_set_text(g_face_temps, "USB 115200");
    } else {
        char tbuf[44];
        if (state.has_chamber) {
            snprintf(tbuf, sizeof(tbuf), "N %.0f\xC2\xB0  B %.0f\xC2\xB0  C %.0f\xC2\xB0",
                     state.nozzle_temp, state.bed_temp, state.chamber_temp);
        } else {
            snprintf(tbuf, sizeof(tbuf), "N %.0f\xC2\xB0   B %.0f\xC2\xB0", state.nozzle_temp, state.bed_temp);
        }
        lv_label_set_text(g_face_temps, tbuf);
    }
    lv_obj_set_style_text_opa(g_face_temps, is_stale ? LV_OPA_50 : LV_OPA_COVER, 0);
}

void update_page1(const TelemetryState &state, uint32_t now_ms, bool is_stale) {
    char buf[32];
    const lv_opa_t opa = (is_stale || !state.has_data) ? LV_OPA_50 : LV_OPA_COVER;

    lv_arc_set_value(g_p1_arc, state.has_data ? static_cast<int32_t>(lroundf(state.progress * 1000.0f)) : 0);
    lv_obj_set_style_arc_color(g_p1_arc, is_stale ? COL_AMBER : g_col_accent, LV_PART_INDICATOR);

    lv_label_set_text(g_p1_badge, friendly_state_label(state, is_stale, now_ms, buf, sizeof(buf)));
    lv_obj_set_style_text_color(g_p1_badge, is_stale ? g_col_warn_txt : g_col_value, 0);

    if (!state.has_data) {
        lv_label_set_text(g_p1_noz_act, "--");
        lv_label_set_text(g_p1_noz_tgt, "OFF");
        lv_label_set_text(g_p1_bed_act, "--");
        lv_label_set_text(g_p1_bed_tgt, "OFF");
        lv_bar_set_value(g_p1_noz_bar, 0, LV_ANIM_OFF);
        lv_bar_set_value(g_p1_bed_bar, 0, LV_ANIM_OFF);
        lv_label_set_text(g_p1_footer, "USB WAIT");
        return;
    }

    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.nozzle_temp);
    lv_label_set_text(g_p1_noz_act, buf);
    lv_obj_set_style_text_opa(g_p1_noz_act, opa, 0);
    if (state.nozzle_target > 0.5f) {
        snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", state.nozzle_target);
        const int32_t pct = static_cast<int32_t>(fminf(100.0f, (state.nozzle_temp / state.nozzle_target) * 100.0f));
        lv_bar_set_value(g_p1_noz_bar, pct, LV_ANIM_OFF);
    } else {
        snprintf(buf, sizeof(buf), "OFF");
        lv_bar_set_value(g_p1_noz_bar, static_cast<int32_t>(fminf(100.0f, (state.nozzle_temp / 260.0f) * 100.0f)), LV_ANIM_OFF);
    }
    lv_label_set_text(g_p1_noz_tgt, buf);

    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.bed_temp);
    lv_label_set_text(g_p1_bed_act, buf);
    lv_obj_set_style_text_opa(g_p1_bed_act, opa, 0);
    if (state.bed_target > 0.5f) {
        snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", state.bed_target);
        const int32_t pct = static_cast<int32_t>(fminf(100.0f, (state.bed_temp / state.bed_target) * 100.0f));
        lv_bar_set_value(g_p1_bed_bar, pct, LV_ANIM_OFF);
    } else {
        snprintf(buf, sizeof(buf), "OFF");
        lv_bar_set_value(g_p1_bed_bar, static_cast<int32_t>(fminf(100.0f, (state.bed_temp / 110.0f) * 100.0f)), LV_ANIM_OFF);
    }
    lv_label_set_text(g_p1_bed_tgt, buf);

    if (state.has_chamber) {
        if (state.chamber_target > 0.5f) {
            snprintf(buf, sizeof(buf), "CHM %.0f\xC2\xB0/%.0f\xC2\xB0", state.chamber_temp, state.chamber_target);
        } else if (strcmp(state.print_state, "printing") == 0) {
            snprintf(buf, sizeof(buf), "CHM %.0f\xC2\xB0   %.0f%%", state.chamber_temp, state.progress * 100.0f);
        } else {
            snprintf(buf, sizeof(buf), "CHM %.0f\xC2\xB0", state.chamber_temp);
        }
    } else {
        snprintf(buf, sizeof(buf), "%.0f%%   %.0f mm/s", state.progress * 100.0f, fabsf(state.live_velocity));
    }
    lv_label_set_text(g_p1_footer, buf);
}

void update_page2(const TelemetryState &state, uint32_t now_ms, bool is_stale) {
    char buf[32];
    const lv_opa_t opa = (is_stale || !state.has_data) ? LV_OPA_50 : LV_OPA_COVER;

    lv_label_set_text(g_p2_badge, friendly_state_label(state, is_stale, now_ms, buf, sizeof(buf)));
    lv_obj_set_style_bg_color(g_p2_badge_bg, is_stale ? COL_AMBER_DK : g_col_accent_dk, 0);
    lv_obj_set_style_text_color(g_p2_badge, is_stale ? g_col_warn_txt : g_col_value, 0);
    lv_obj_set_style_arc_color(g_p2_arc, is_stale ? COL_AMBER : g_col_accent, LV_PART_INDICATOR);

    if (!state.has_data) {
        lv_arc_set_value(g_p2_arc, 0);
        lv_label_set_text(g_p2_bottom, "USB 115200");
        return;
    }

    lv_arc_set_value(g_p2_arc, static_cast<int32_t>(lroundf(state.progress * 1000.0f)));

    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.nozzle_temp);
    lv_label_set_text(g_p2_noz_val, buf);
    lv_obj_set_style_text_opa(g_p2_noz_val, opa, 0);
    if (state.nozzle_target > 0.5f) snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", state.nozzle_target);
    else snprintf(buf, sizeof(buf), "OFF");
    lv_label_set_text(g_p2_noz_tgt, buf);

    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0", state.bed_temp);
    lv_label_set_text(g_p2_bed_val, buf);
    lv_obj_set_style_text_opa(g_p2_bed_val, opa, 0);
    if (state.bed_target > 0.5f) snprintf(buf, sizeof(buf), "/ %.0f\xC2\xB0", state.bed_target);
    else snprintf(buf, sizeof(buf), "OFF");
    lv_label_set_text(g_p2_bed_tgt, buf);

    snprintf(buf, sizeof(buf), "%.0f", fabsf(state.live_velocity));
    lv_label_set_text(g_p2_spd_val, buf);
    lv_obj_set_style_text_opa(g_p2_spd_val, opa, 0);

    if (state.live_extruder_vel > 0.05f) {
        snprintf(buf, sizeof(buf), "+%.1f", state.live_extruder_vel);
        lv_obj_set_style_text_color(g_p2_ext_val, g_col_ok_txt, 0);
    } else if (state.live_extruder_vel < -0.05f) {
        snprintf(buf, sizeof(buf), "%.1f", state.live_extruder_vel);
        lv_obj_set_style_text_color(g_p2_ext_val, COL_RETRACT, 0);
    } else {
        snprintf(buf, sizeof(buf), "0.0");
        lv_obj_set_style_text_color(g_p2_ext_val, g_col_muted, 0);
    }
    lv_label_set_text(g_p2_ext_val, buf);
    lv_obj_set_style_text_opa(g_p2_ext_val, opa, 0);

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
    lv_label_set_text(g_p2_acc, buf);
    lv_obj_set_style_text_opa(g_p2_acc, opa, 0);

    if (is_stale) {
        lv_label_set_text(g_p2_bottom, "NO SIGNAL");
        lv_obj_set_style_text_color(g_p2_bottom, g_col_warn_txt, 0);
    } else {
        snprintf(buf, sizeof(buf), "%.1f%%   %.1fm", state.progress * 100.0f, state.filament_used / 1000.0f);
        lv_label_set_text(g_p2_bottom, buf);
        lv_obj_set_style_text_color(g_p2_bottom, g_col_value, 0);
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
    if (scr) {
        lv_obj_set_style_bg_color(scr, g_col_bg, 0);
    }
    if (g_lid_left)    lv_obj_set_style_bg_color(g_lid_left,  g_col_bg, 0);
    if (g_lid_right)   lv_obj_set_style_bg_color(g_lid_right, g_col_bg, 0);
    if (g_face_status) lv_obj_set_style_text_color(g_face_status, g_col_value, 0);
    if (g_face_temps)  lv_obj_set_style_text_color(g_face_temps, g_col_muted, 0);

    if (g_heat_actual) lv_obj_set_style_text_color(g_heat_actual, g_col_value, 0);
    if (g_heat_title)  lv_obj_set_style_text_color(g_heat_title, g_col_muted, 0);
    if (g_heat_target) lv_obj_set_style_text_color(g_heat_target, g_col_text, 0);

    if (g_print_file)  lv_obj_set_style_text_color(g_print_file, g_col_muted, 0);
    if (g_print_pct)   lv_obj_set_style_text_color(g_print_pct, g_col_value, 0);
    if (g_print_eta)   lv_obj_set_style_text_color(g_print_eta, g_col_text, 0);
    if (g_print_meta)  lv_obj_set_style_text_color(g_print_meta, g_col_muted, 0);
    if (g_print_temps) lv_obj_set_style_text_color(g_print_temps, g_col_text, 0);

    if (g_gif_temps_bg) {
        lv_obj_set_style_bg_color(g_gif_temps_bg, g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_gif_temps_bg, g_col_divider, 0);
    }
    if (g_gif_temps_lbl) lv_obj_set_style_text_color(g_gif_temps_lbl, g_col_text, 0);

    if (g_p0_arc) {
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent_dk, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_p0_arc, g_col_accent, LV_PART_INDICATOR);
    }
    if (g_p1_arc)      lv_obj_set_style_arc_color(g_p1_arc, g_col_accent_dk, LV_PART_MAIN);
    if (g_p1_badge)    lv_obj_set_style_text_color(g_p1_badge, g_col_value, 0);
    if (g_p1_noz_card) {
        lv_obj_set_style_bg_color(g_p1_noz_card, g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_p1_noz_card, g_col_accent, 0);
    }
    if (g_p1_noz_hdr)  lv_obj_set_style_text_color(g_p1_noz_hdr, g_col_accent, 0);
    if (g_p1_noz_act)  lv_obj_set_style_text_color(g_p1_noz_act, g_col_value, 0);
    if (g_p1_noz_bar) {
        lv_obj_set_style_bg_color(g_p1_noz_bar, g_col_divider, LV_PART_MAIN);
        lv_obj_set_style_bg_color(g_p1_noz_bar, g_col_accent, LV_PART_INDICATOR);
    }
    if (g_p1_noz_tgt)  lv_obj_set_style_text_color(g_p1_noz_tgt, g_col_text, 0);

    if (g_p1_bed_card) {
        lv_obj_set_style_bg_color(g_p1_bed_card, g_col_card_bg, 0);
        lv_obj_set_style_border_color(g_p1_bed_card, g_col_bed, 0);
    }
    if (g_p1_bed_hdr)  lv_obj_set_style_text_color(g_p1_bed_hdr, g_col_bed, 0);
    if (g_p1_bed_act)  lv_obj_set_style_text_color(g_p1_bed_act, g_col_value, 0);
    if (g_p1_bed_bar) {
        lv_obj_set_style_bg_color(g_p1_bed_bar, g_col_divider, LV_PART_MAIN);
        lv_obj_set_style_bg_color(g_p1_bed_bar, g_col_bed, LV_PART_INDICATOR);
    }
    if (g_p1_bed_tgt)  lv_obj_set_style_text_color(g_p1_bed_tgt, g_col_text, 0);
    if (g_p1_footer)   lv_obj_set_style_text_color(g_p1_footer, g_col_muted, 0);

    if (g_p2_arc)     lv_obj_set_style_arc_color(g_p2_arc, g_col_accent_dk, LV_PART_MAIN);
    if (g_p2_noz_hdr) lv_obj_set_style_text_color(g_p2_noz_hdr, g_col_accent, 0);
    if (g_p2_noz_val) lv_obj_set_style_text_color(g_p2_noz_val, g_col_value, 0);
    if (g_p2_noz_tgt) lv_obj_set_style_text_color(g_p2_noz_tgt, g_col_muted, 0);
    if (g_p2_bed_hdr) lv_obj_set_style_text_color(g_p2_bed_hdr, g_col_bed, 0);
    if (g_p2_bed_val) lv_obj_set_style_text_color(g_p2_bed_val, g_col_value, 0);
    if (g_p2_bed_tgt) lv_obj_set_style_text_color(g_p2_bed_tgt, g_col_muted, 0);
    if (g_p2_div)     lv_obj_set_style_bg_color(g_p2_div, g_col_divider, 0);
    if (g_p2_spd_hdr) lv_obj_set_style_text_color(g_p2_spd_hdr, g_col_muted, 0);
    if (g_p2_spd_val) lv_obj_set_style_text_color(g_p2_spd_val, g_col_text, 0);
    if (g_p2_ext_hdr) lv_obj_set_style_text_color(g_p2_ext_hdr, g_col_muted, 0);
    if (g_p2_acc)     lv_obj_set_style_text_color(g_p2_acc, g_col_muted, 0);
    if (g_p2_bottom)  lv_obj_set_style_text_color(g_p2_bottom, g_col_value, 0);

    if (!cfg.use_gifs) {
        ui_stop_gif();
    }
    ui_menu_apply_config(cfg);
    refresh_page_visibility();
}

void ui_set_action_callback(UiActionCallback cb) {
    ui_menu_set_action_callback(cb);
}

void ui_set_config_callback(UiConfigChangedCallback cb) {
    ui_menu_set_config_callback(cb);
}

bool ui_is_menu_open() {
    return ui_menu_is_open();
}

void ui_open_menu(const TelemetryState &state, const DeviceConfig &cfg) {
    ui_stop_gif();
    ui_menu_open_hub(state, cfg);
}

bool ui_menu_back() {
    return ui_menu_handle_back();
}

void ui_init(DeviceConfig *cfg) {
    compute_palette(*cfg);

    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, g_col_bg, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    build_page0(scr);
    build_page1(scr);
    build_page2(scr);

    const int16_t dot_x[UI_PAGE_COUNT] = {-12, 0, 12};
    for (uint8_t i = 0; i < UI_PAGE_COUNT; ++i) {
        lv_obj_t *d = lv_obj_create(scr);
        lv_obj_set_size(d, 5, 5);
        lv_obj_align(d, LV_ALIGN_BOTTOM_MID, dot_x[i], -18);
        lv_obj_set_style_radius(d, 3, 0);
        lv_obj_set_style_border_width(d, 0, 0);
        lv_obj_set_style_pad_all(d, 0, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        g_dots[i] = d;
    }

    ui_menu_init(scr, cfg);

    // Toast stays dark-pill + white text so it pops clearly on both light & dark themes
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
    if (g_toast_bg && g_toast_until != 0 && static_cast<int32_t>(now_ms - g_toast_until) >= 0) {
        lv_obj_add_flag(g_toast_bg, LV_OBJ_FLAG_HIDDEN);
        g_toast_until = 0;
    }
    if (gif_manager_is_uploading() && ui_menu_is_open()) {
        ui_menu_close();
    }
    if (ui_menu_is_open()) {
        ui_menu_update(state, cfg, is_stale);
        return;
    }
    if (g_page == 0) {
        update_page0(state, cfg, now_ms, is_stale);
    } else if (g_page == 1) {
        update_page1(state, now_ms, is_stale);
    } else {
        update_page2(state, now_ms, is_stale);
    }
}
