#include "ui_menu.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

enum class MenuScreen : uint8_t {
    Closed = 0,
    Hub,
    Temp,
    Move,
    Extrude,
};

enum class HeaterSel : uint8_t {
    Nozzle = 0,
    Bed,
    Chamber,
};

constexpr lv_color_t COL_WHITE = LV_COLOR_MAKE(0xFF, 0xFF, 0xFF);
constexpr lv_color_t COL_MUTED = LV_COLOR_MAKE(0x94, 0xA3, 0xB8);
constexpr lv_color_t COL_AMBER = LV_COLOR_MAKE(0xFF, 0x9F, 0x1C);
constexpr lv_color_t COL_GREEN = LV_COLOR_MAKE(0x2E, 0xCC, 0x71);
constexpr lv_color_t COL_CARD  = LV_COLOR_MAKE(0x16, 0x1A, 0x24);
constexpr lv_color_t COL_BTN   = LV_COLOR_MAKE(0x1E, 0x24, 0x33);

MenuScreen g_screen = MenuScreen::Closed;
UiActionCallback g_action_cb = nullptr;
DeviceConfig g_cfg_cache;
TelemetryState g_state_cache;
bool g_stale_cache = true;
uint32_t g_last_btn_ms = 0;

lv_color_t g_col_bg     = LV_COLOR_MAKE(0x00, 0x00, 0x00);
lv_color_t g_col_accent = LV_COLOR_MAKE(0xC0, 0x2F, 0x30);
lv_color_t g_col_value  = LV_COLOR_MAKE(0xFF, 0xD1, 0x64);
lv_color_t g_col_bed    = LV_COLOR_MAKE(0x38, 0xBD, 0xF8);

// Root menu container (opaque round overlay over monitoring pages)
lv_obj_t *g_root = nullptr;

// --- Hub ---
lv_obj_t *g_hub_layer = nullptr;
lv_obj_t *g_hub_title = nullptr;
lv_obj_t *g_hub_btn_temp = nullptr;
lv_obj_t *g_hub_btn_move = nullptr;
lv_obj_t *g_hub_btn_ext  = nullptr;
lv_obj_t *g_hub_btn_cool = nullptr;

// --- Temp ---
lv_obj_t *g_temp_layer = nullptr;
lv_obj_t *g_temp_tab_noz = nullptr;
lv_obj_t *g_temp_tab_bed = nullptr;
lv_obj_t *g_temp_tab_chm = nullptr;
lv_obj_t *g_temp_readout = nullptr;
lv_obj_t *g_temp_btn_set = nullptr;
HeaterSel g_heater = HeaterSel::Nozzle;
int16_t   g_pending_target = 0;

// --- Move / Level ---
lv_obj_t *g_move_layer = nullptr;
lv_obj_t *g_move_btn_home  = nullptr;
lv_obj_t *g_move_btn_level = nullptr;
lv_obj_t *g_move_lbl_level = nullptr;
lv_obj_t *g_move_btn_mesh  = nullptr;
lv_obj_t *g_move_btn_off   = nullptr;

// --- Extrude ---
lv_obj_t *g_ext_layer = nullptr;
lv_obj_t *g_ext_status = nullptr;
lv_obj_t *g_ext_d10 = nullptr;
lv_obj_t *g_ext_d25 = nullptr;
lv_obj_t *g_ext_d50 = nullptr;
lv_obj_t *g_ext_btn_ret = nullptr;
lv_obj_t *g_ext_btn_ext = nullptr;
lv_obj_t *g_ext_btn_unload = nullptr;
lv_obj_t *g_ext_btn_load   = nullptr;
int16_t   g_ext_dist = 25;

void set_hidden(lv_obj_t *obj, bool hidden) {
    if (!obj) return;
    if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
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

lv_obj_t *make_btn(
    lv_obj_t *parent,
    int16_t w,
    int16_t h,
    int16_t x,
    int16_t y,
    const char *txt,
    const lv_font_t *font,
    lv_color_t border_col,
    lv_event_cb_t cb,
    void *user_data = nullptr,
    lv_obj_t **out_lbl = nullptr
) {
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(b, (h <= 32) ? (h / 2) : 14, 0);
    lv_obj_set_style_bg_color(b, COL_BTN, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, border_col, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, border_col, LV_STATE_PRESSED);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);

    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, COL_WHITE, 0);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    if (out_lbl) *out_lbl = l;

    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    }
    return b;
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

void refresh_temp_widgets() {
    if (!g_temp_readout) return;
    const bool has_chm = (g_state_cache.caps & KNOMI_CAP_CHAMBER_HEATER) != 0;
    set_hidden(g_temp_tab_chm, !has_chm);
    if (has_chm) {
        lv_obj_align(g_temp_tab_noz, LV_ALIGN_CENTER, -54, -76);
        lv_obj_align(g_temp_tab_bed, LV_ALIGN_CENTER,   0, -76);
        lv_obj_align(g_temp_tab_chm, LV_ALIGN_CENTER,  54, -76);
    } else {
        lv_obj_align(g_temp_tab_noz, LV_ALIGN_CENTER, -34, -76);
        lv_obj_align(g_temp_tab_bed, LV_ALIGN_CENTER,  34, -76);
    }
    if (!has_chm && g_heater == HeaterSel::Chamber) {
        g_heater = HeaterSel::Nozzle;
        g_pending_target = heater_live_target(g_heater);
    }

    auto style_tab = [](lv_obj_t *btn, bool active, lv_color_t col) {
        if (!btn) return;
        lv_obj_set_style_bg_color(btn, active ? col : COL_CARD, 0);
        lv_obj_set_style_border_color(btn, col, 0);
    };
    style_tab(g_temp_tab_noz, g_heater == HeaterSel::Nozzle,  g_col_accent);
    style_tab(g_temp_tab_bed, g_heater == HeaterSel::Bed,     g_col_bed);
    style_tab(g_temp_tab_chm, g_heater == HeaterSel::Chamber, g_col_value);

    char buf[36];
    const float cur = heater_current_temp(g_heater);
    if (g_pending_target > 0) {
        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0  >  %d\xC2\xB0", cur, static_cast<int>(g_pending_target));
    } else {
        snprintf(buf, sizeof(buf), "%.0f\xC2\xB0  >  OFF", cur);
    }
    lv_label_set_text(g_temp_readout, buf);
}

void refresh_ext_widgets() {
    auto style_pill = [](lv_obj_t *btn, bool active) {
        if (!btn) return;
        lv_obj_set_style_bg_color(btn, active ? g_col_accent : COL_CARD, 0);
        lv_obj_set_style_border_color(btn, active ? g_col_value : COL_MUTED, 0);
    };
    style_pill(g_ext_d10, g_ext_dist == 10);
    style_pill(g_ext_d25, g_ext_dist == 25);
    style_pill(g_ext_d50, g_ext_dist == 50);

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
            lv_obj_set_style_text_color(g_ext_status, COL_AMBER, 0);
        } else if (!can_ext) {
            snprintf(buf, sizeof(buf), "COLD (%.0f\xC2\xB0) HEAT FIRST", g_state_cache.nozzle_temp);
            lv_label_set_text(g_ext_status, buf);
            lv_obj_set_style_text_color(g_ext_status, COL_AMBER, 0);
        } else {
            snprintf(buf, sizeof(buf), "NOZ %.0f\xC2\xB0  READY", g_state_cache.nozzle_temp);
            lv_label_set_text(g_ext_status, buf);
            lv_obj_set_style_text_color(g_ext_status, COL_GREEN, 0);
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

void show_screen(MenuScreen s) {
    g_screen = s;
    const bool open = (s != MenuScreen::Closed);
    set_hidden(g_root, !open);
    if (!open) return;

    lv_obj_move_foreground(g_root);
    set_hidden(g_hub_layer,  s != MenuScreen::Hub);
    set_hidden(g_temp_layer, s != MenuScreen::Temp);
    set_hidden(g_move_layer, s != MenuScreen::Move);
    set_hidden(g_ext_layer,  s != MenuScreen::Extrude);

    if (s == MenuScreen::Temp) {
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
    }
}

// --- Event Callbacks ---

void on_close_click(lv_event_t *) {
    if (!btn_debounce()) return;
    show_screen(MenuScreen::Closed);
}

void on_back_hub_click(lv_event_t *) {
    if (!btn_debounce()) return;
    show_screen(MenuScreen::Hub);
}

void on_hub_open(lv_event_t *e) {
    if (!btn_debounce()) return;
    const uintptr_t target = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
    show_screen(static_cast<MenuScreen>(target));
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

void on_temp_step(lv_event_t *e) {
    if (!btn_debounce()) return;
    const intptr_t delta = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
    int32_t next = static_cast<int32_t>(g_pending_target) + static_cast<int32_t>(delta);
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

void on_temp_off_heater(lv_event_t *) {
    if (!btn_debounce()) return;
    g_pending_target = 0;
    refresh_temp_widgets();
    const char *hname = "extruder";
    if (g_heater == HeaterSel::Bed) hname = "heater_bed";
    else if (g_heater == HeaterSel::Chamber) hname = "chamber";
    char extra[64];
    snprintf(extra, sizeof(extra), "\"heater\":\"%s\",\"target\":0", hname);
    emit_action("set_temp", extra);
}

void on_preset_click(lv_event_t *e) {
    if (!btn_debounce()) return;
    const uintptr_t idx = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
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

void build_hub() {
    g_hub_layer = make_sublayer(g_root);
    g_hub_title = make_lbl(g_hub_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_TOP_MID, 0, 22, "CONTROL");

    g_hub_btn_temp = make_btn(g_hub_layer, 82, 52, -45, -24, "TEMP",     &lv_font_montserrat_14, g_col_accent, on_hub_open, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Temp)));
    g_hub_btn_move = make_btn(g_hub_layer, 82, 52,  45, -24, "MOVE",     &lv_font_montserrat_14, g_col_bed,    on_hub_open, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Move)));
    g_hub_btn_ext  = make_btn(g_hub_layer, 82, 52, -45,  34, "EXTRUDE",  &lv_font_montserrat_14, g_col_value,  on_hub_open, reinterpret_cast<void *>(static_cast<uintptr_t>(MenuScreen::Extrude)));
    g_hub_btn_cool = make_btn(g_hub_layer, 82, 52,  45,  34, "COOLDOWN", &lv_font_montserrat_12, COL_GREEN,    on_simple_action, const_cast<char *>("cooldown"));

    make_btn(g_hub_layer, 86, 28, 0, 86, "CLOSE", &lv_font_montserrat_12, COL_MUTED, on_close_click);
}

void build_temp() {
    g_temp_layer = make_sublayer(g_root);

    g_temp_tab_noz = make_btn(g_temp_layer, 52, 26, -54, -76, "NOZ", &lv_font_montserrat_12, g_col_accent, on_heater_select, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Nozzle)));
    g_temp_tab_bed = make_btn(g_temp_layer, 52, 26,   0, -76, "BED", &lv_font_montserrat_12, g_col_bed,    on_heater_select, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Bed)));
    g_temp_tab_chm = make_btn(g_temp_layer, 52, 26,  54, -76, "CHM", &lv_font_montserrat_12, g_col_value,  on_heater_select, reinterpret_cast<void *>(static_cast<uintptr_t>(HeaterSel::Chamber)));

    g_temp_readout = make_lbl(g_temp_layer, &lv_font_montserrat_20, g_col_value, LV_ALIGN_CENTER, 0, -40, "-- > OFF");

    make_btn(g_temp_layer, 44, 32, -72,  -2, "-10", &lv_font_montserrat_12, COL_MUTED,    on_temp_step, reinterpret_cast<void *>(static_cast<intptr_t>(-10)));
    make_btn(g_temp_layer, 44, 32, -24,  -2, "-5",  &lv_font_montserrat_12, COL_MUTED,    on_temp_step, reinterpret_cast<void *>(static_cast<intptr_t>(-5)));
    make_btn(g_temp_layer, 44, 32,  24,  -2, "+5",  &lv_font_montserrat_12, g_col_accent, on_temp_step, reinterpret_cast<void *>(static_cast<intptr_t>(5)));
    make_btn(g_temp_layer, 44, 32,  72,  -2, "+10", &lv_font_montserrat_12, g_col_accent, on_temp_step, reinterpret_cast<void *>(static_cast<intptr_t>(10)));

    make_btn(g_temp_layer, 44, 30, -72,  38, "PLA",  &lv_font_montserrat_12, g_col_value, on_preset_click, reinterpret_cast<void *>(static_cast<uintptr_t>(0)));
    make_btn(g_temp_layer, 44, 30, -24,  38, "PETG", &lv_font_montserrat_12, g_col_bed,   on_preset_click, reinterpret_cast<void *>(static_cast<uintptr_t>(1)));
    make_btn(g_temp_layer, 44, 30,  24,  38, "ABS",  &lv_font_montserrat_12, g_col_accent,on_preset_click, reinterpret_cast<void *>(static_cast<uintptr_t>(2)));
    make_btn(g_temp_layer, 44, 30,  72,  38, "OFF",  &lv_font_montserrat_12, COL_MUTED,   on_temp_off_heater);

    make_btn(g_temp_layer, 68, 30, -40, 82, "BACK", &lv_font_montserrat_12, COL_MUTED, on_back_hub_click);
    g_temp_btn_set = make_btn(g_temp_layer, 68, 30,  40, 82, "SET",  &lv_font_montserrat_14, COL_GREEN, on_temp_apply);
}

void build_move() {
    g_move_layer = make_sublayer(g_root);
    make_lbl(g_move_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_TOP_MID, 0, 22, "MOVE & LEVEL");

    g_move_btn_home  = make_btn(g_move_layer, 82, 52, -45, -24, "HOME ALL",   &lv_font_montserrat_12, g_col_accent, on_simple_action, const_cast<char *>("home"));
    g_move_btn_level = make_btn(g_move_layer, 82, 52,  45, -24, "Z-TILT",     &lv_font_montserrat_14, g_col_bed,    on_simple_action, const_cast<char *>("level"), &g_move_lbl_level);
    g_move_btn_mesh  = make_btn(g_move_layer, 82, 52, -45,  34, "BED MESH",   &lv_font_montserrat_12, g_col_value,  on_simple_action, const_cast<char *>("bed_mesh"));
    g_move_btn_off   = make_btn(g_move_layer, 82, 52,  45,  34, "MOTORS OFF", &lv_font_montserrat_12, COL_MUTED,    on_simple_action, const_cast<char *>("motors_off"));

    make_btn(g_move_layer, 86, 28, 0, 86, "BACK", &lv_font_montserrat_12, COL_MUTED, on_back_hub_click);
}

void build_extrude() {
    g_ext_layer = make_sublayer(g_root);
    make_lbl(g_ext_layer, &lv_font_montserrat_14, g_col_value, LV_ALIGN_TOP_MID, 0, 20, "EXTRUDE");
    g_ext_status = make_lbl(g_ext_layer, &lv_font_montserrat_12, COL_MUTED, LV_ALIGN_TOP_MID, 0, 42, "NOZ --");

    g_ext_d10 = make_btn(g_ext_layer, 52, 26, -56, -42, "10mm", &lv_font_montserrat_12, COL_MUTED, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(10)));
    g_ext_d25 = make_btn(g_ext_layer, 52, 26,   0, -42, "25mm", &lv_font_montserrat_12, COL_MUTED, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(25)));
    g_ext_d50 = make_btn(g_ext_layer, 52, 26,  56, -42, "50mm", &lv_font_montserrat_12, COL_MUTED, on_ext_dist, reinterpret_cast<void *>(static_cast<intptr_t>(50)));

    g_ext_btn_ret = make_btn(g_ext_layer, 84, 42, -46,  4, "RETRACT", &lv_font_montserrat_12, g_col_bed,    on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(-1)));
    g_ext_btn_ext = make_btn(g_ext_layer, 84, 42,  46,  4, "EXTRUDE", &lv_font_montserrat_12, g_col_accent, on_ext_move, reinterpret_cast<void *>(static_cast<intptr_t>(1)));

    g_ext_btn_unload = make_btn(g_ext_layer, 76, 28, -42, 48, "UNLOAD", &lv_font_montserrat_12, COL_AMBER, on_simple_action, const_cast<char *>("unload_filament"));
    g_ext_btn_load   = make_btn(g_ext_layer, 76, 28,  42, 48, "LOAD",   &lv_font_montserrat_12, COL_GREEN, on_simple_action, const_cast<char *>("load_filament"));

    make_btn(g_ext_layer, 86, 28, 0, 86, "BACK", &lv_font_montserrat_12, COL_MUTED, on_back_hub_click);
}

}  // namespace

void ui_menu_init(lv_obj_t *scr, const DeviceConfig &cfg) {
    g_cfg_cache = cfg;
    g_col_bg     = lv_color_hex(cfg.bg_hex);
    g_col_accent = lv_color_hex(cfg.accent_hex);
    g_col_value  = lv_color_hex(cfg.value_hex);
    g_col_bed    = lv_color_hex(cfg.bed_hex);

    g_root = lv_obj_create(scr);
    lv_obj_set_size(g_root, 240, 240);
    lv_obj_center(g_root);
    lv_obj_set_style_bg_color(g_root, g_col_bg, 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_root, 0, 0);
    lv_obj_set_style_pad_all(g_root, 0, 0);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

    build_hub();
    build_temp();
    build_move();
    build_extrude();

    show_screen(MenuScreen::Closed);
}

void ui_menu_set_action_callback(UiActionCallback cb) {
    g_action_cb = cb;
}

void ui_menu_apply_config(const DeviceConfig &cfg) {
    g_cfg_cache = cfg;
    g_col_bg     = lv_color_hex(cfg.bg_hex);
    g_col_accent = lv_color_hex(cfg.accent_hex);
    g_col_value  = lv_color_hex(cfg.value_hex);
    g_col_bed    = lv_color_hex(cfg.bed_hex);

    if (g_root)         lv_obj_set_style_bg_color(g_root, g_col_bg, 0);
    if (g_hub_title)    lv_obj_set_style_text_color(g_hub_title, g_col_value, 0);
    if (g_hub_btn_temp) lv_obj_set_style_border_color(g_hub_btn_temp, g_col_accent, 0);
    if (g_hub_btn_move) lv_obj_set_style_border_color(g_hub_btn_move, g_col_bed, 0);
    if (g_hub_btn_ext)  lv_obj_set_style_border_color(g_hub_btn_ext, g_col_value, 0);
    if (g_temp_readout) lv_obj_set_style_text_color(g_temp_readout, g_col_value, 0);
}

bool ui_menu_is_open() {
    return g_screen != MenuScreen::Closed;
}

void ui_menu_open_hub(const TelemetryState &state, const DeviceConfig &cfg) {
    g_state_cache = state;
    g_cfg_cache = cfg;
    show_screen(MenuScreen::Hub);
}

void ui_menu_close() {
    show_screen(MenuScreen::Closed);
}

bool ui_menu_handle_back() {
    if (g_screen == MenuScreen::Closed) return false;
    if (g_screen == MenuScreen::Hub) {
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
        lv_obj_set_style_text_color(g_hub_title, (is_stale || !ctrl_ok) ? COL_AMBER : g_col_value, 0);
    } else if (g_screen == MenuScreen::Temp) {
        refresh_temp_widgets();
    } else if (g_screen == MenuScreen::Move) {
        refresh_move_widgets();
    } else if (g_screen == MenuScreen::Extrude) {
        refresh_ext_widgets();
    }
}
