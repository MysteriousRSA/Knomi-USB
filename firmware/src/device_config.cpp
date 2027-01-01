#include "device_config.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display_rotation.h"
#include "gif_manager.h"
#include "protocol.h"

namespace {

constexpr const char *CONFIG_PATH = "/config.json";

bool parse_hex_color(const char *s, uint32_t &out_hex) {
    if (!s) return false;
    if (s[0] == '#') s++;
    if (strlen(s) != 6) return false;
    char *end = nullptr;
    unsigned long val = strtoul(s, &end, 16);
    if (!end || *end != '\0') return false;
    out_hex = static_cast<uint32_t>(val & 0xFFFFFFUL);
    return true;
}

void format_hex_color(uint32_t hex, char *out, size_t out_size) {
    snprintf(out, out_size, "#%06lX", static_cast<unsigned long>(hex & 0xFFFFFFUL));
}

void format_cfg_reply(const DeviceConfig &cfg, const char *op, bool ok, char *out, size_t out_size) {
    char c_acc[10], c_val[10], c_bed[10], c_bg[10];
    format_hex_color(cfg.accent_hex, c_acc, sizeof(c_acc));
    format_hex_color(cfg.value_hex, c_val, sizeof(c_val));
    format_hex_color(cfg.bed_hex, c_bed, sizeof(c_bed));
    format_hex_color(cfg.bg_hex, c_bg, sizeof(c_bg));

    char body[512];
    int n = snprintf(
        body,
        sizeof(body),
        "@K1CR,{\"op\":\"%s\",\"ok\":%u,\"accent\":\"%s\",\"value\":\"%s\",\"bed\":\"%s\",\"bg\":\"%s\","
        "\"brightness\":%u,\"stale_brightness\":%u,\"rotation\":%u,\"rotation_deg\":%u,\"default_page\":%u,"
        "\"use_gifs\":%s,\"print_gif\":%s,\"gif_temps\":%s,\"sleep_min\":%u,\"sleep_brightness\":%u,\"complete_sec\":%u,"
        "\"presets\":{\"pla\":[%u,%u],\"petg\":[%u,%u],\"abs\":[%u,%u]}}",
        op,
        ok ? 1U : 0U,
        c_acc,
        c_val,
        c_bed,
        c_bg,
        static_cast<unsigned>(cfg.brightness),
        static_cast<unsigned>(cfg.stale_brightness),
        legacy_rotation_id(cfg.rotation_deg),
        static_cast<unsigned>(cfg.rotation_deg),
        static_cast<unsigned>(cfg.default_page),
        cfg.use_gifs ? "true" : "false",
        cfg.print_gif ? "true" : "false",
        cfg.gif_temps ? "true" : "false",
        static_cast<unsigned>(cfg.sleep_min),
        static_cast<unsigned>(cfg.sleep_brightness),
        static_cast<unsigned>(cfg.complete_sec),
        static_cast<unsigned>(cfg.pla_noz),
        static_cast<unsigned>(cfg.pla_bed),
        static_cast<unsigned>(cfg.petg_noz),
        static_cast<unsigned>(cfg.petg_bed),
        static_cast<unsigned>(cfg.abs_noz),
        static_cast<unsigned>(cfg.abs_bed)
    );
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(body)) {
        out[0] = '\0';
        return;
    }
    uint16_t crc = protocol_crc16_ccitt(reinterpret_cast<const uint8_t *>(body), static_cast<size_t>(n));
    snprintf(out, out_size, "%s*%04X\n", body, crc);
}

uint16_t clamp_temp(int v, int hi) {
    if (v < 0) return 0;
    if (v > hi) return static_cast<uint16_t>(hi);
    return static_cast<uint16_t>(v);
}

void apply_json_fields(JsonObject obj, DeviceConfig &cfg) {
    uint32_t col = 0;
    if (obj.containsKey("primary")   && parse_hex_color(obj["primary"]   | "", col)) cfg.accent_hex = col;
    if (obj.containsKey("secondary") && parse_hex_color(obj["secondary"] | "", col)) cfg.bed_hex    = col;
    if (obj.containsKey("accent")    && parse_hex_color(obj["accent"]    | "", col)) cfg.accent_hex = col;
    if (obj.containsKey("value")     && parse_hex_color(obj["value"]     | "", col)) cfg.value_hex  = col;
    if (obj.containsKey("bed")       && parse_hex_color(obj["bed"]       | "", col)) cfg.bed_hex    = col;
    if (obj.containsKey("bg")        && parse_hex_color(obj["bg"]        | "", col)) cfg.bg_hex     = col;

    if (obj.containsKey("brightness")) {
        int v = obj["brightness"].as<int>();
        if (v < 1) v = 1;
        if (v > 16) v = 16;
        cfg.brightness = static_cast<uint8_t>(v);
    }
    if (obj.containsKey("stale_brightness")) {
        int v = obj["stale_brightness"].as<int>();
        if (v < 1) v = 1;
        if (v > 16) v = 16;
        cfg.stale_brightness = static_cast<uint8_t>(v);
    }
    if (obj["rotation_deg"].is<int>()) {
        cfg.rotation_deg = normalize_rotation(obj["rotation_deg"].as<int>());
    } else if (obj.containsKey("rotation")) {
        int v = obj["rotation"].as<int>();
        if (v < 0) v = 0;
        cfg.rotation_deg = legacy_rotation_degrees(v);
    }
    if (obj.containsKey("default_page")) {
        int v = obj["default_page"].as<int>();
        if (v < 0) v = 0;
        if (v > 5) v = 5;
        cfg.default_page = static_cast<uint8_t>(v);
    }
    if (obj.containsKey("use_gifs"))  cfg.use_gifs  = obj["use_gifs"].as<bool>();
    if (obj.containsKey("print_gif")) cfg.print_gif = obj["print_gif"].as<bool>();
    if (obj.containsKey("gif_temps")) cfg.gif_temps = obj["gif_temps"].as<bool>();
    if (obj.containsKey("sleep_min")) {
        int v = obj["sleep_min"].as<int>();
        if (v < 0) v = 0;
        if (v > 120) v = 120;
        cfg.sleep_min = static_cast<uint8_t>(v);
    }
    if (obj.containsKey("sleep_brightness")) {
        int v = obj["sleep_brightness"].as<int>();
        if (v < 0) v = 0;
        if (v > 15) v = 15;
        cfg.sleep_brightness = static_cast<uint8_t>(v);
    }
    if (obj.containsKey("complete_sec")) {
        int v = obj["complete_sec"].as<int>();
        if (v < 0) v = 0;
        if (v > 7200) v = 7200;
        cfg.complete_sec = static_cast<uint16_t>(v);
    }

    if (obj.containsKey("presets") && obj["presets"].is<JsonObject>()) {
        JsonObject pr = obj["presets"].as<JsonObject>();
        if (pr["pla"].is<JsonArray>() && pr["pla"].size() >= 2) {
            cfg.pla_noz = clamp_temp(pr["pla"][0].as<int>(), 320);
            cfg.pla_bed = clamp_temp(pr["pla"][1].as<int>(), 130);
        }
        if (pr["petg"].is<JsonArray>() && pr["petg"].size() >= 2) {
            cfg.petg_noz = clamp_temp(pr["petg"][0].as<int>(), 320);
            cfg.petg_bed = clamp_temp(pr["petg"][1].as<int>(), 130);
        }
        if (pr["abs"].is<JsonArray>() && pr["abs"].size() >= 2) {
            cfg.abs_noz = clamp_temp(pr["abs"][0].as<int>(), 320);
            cfg.abs_bed = clamp_temp(pr["abs"][1].as<int>(), 130);
        }
    }
}

}  // namespace

void device_config_defaults(DeviceConfig &cfg) {
    cfg.accent_hex       = 0xC02F30;  // Stock BTT KNOMI crimson
    cfg.value_hex        = 0xFFD164;  // Stock KNOMI warm gold
    cfg.bed_hex          = 0x38BDF8;  // Cool blue bed accent
    cfg.bg_hex           = 0x000000;  // Pure black glass bezel
    cfg.brightness       = 16;
    cfg.stale_brightness = 10;
    cfg.rotation_deg     = 0;
    cfg.default_page     = 0;
    cfg.use_gifs         = true;
    cfg.print_gif        = false;
    cfg.gif_temps        = true;
    cfg.pla_noz          = 210;
    cfg.pla_bed          = 60;
    cfg.petg_noz         = 240;
    cfg.petg_bed         = 80;
    cfg.abs_noz          = 255;
    cfg.abs_bed          = 105;
    cfg.sleep_min        = 0;
    cfg.sleep_brightness = 0;
    cfg.complete_sec     = 180;
}

bool device_config_load(DeviceConfig &cfg) {
    device_config_defaults(cfg);
    if (!gif_manager_ready() || !LittleFS.exists(CONFIG_PATH)) {
        return false;
    }
    File f = LittleFS.open(CONFIG_PATH, "r");
    if (!f) {
        return false;
    }
    StaticJsonDocument<768> doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (err || !doc.is<JsonObject>()) {
        return false;
    }
    apply_json_fields(doc.as<JsonObject>(), cfg);
    return true;
}

bool device_config_save(const DeviceConfig &cfg) {
    if (!gif_manager_ready()) {
        return false;
    }
    char c_acc[10], c_val[10], c_bed[10], c_bg[10];
    format_hex_color(cfg.accent_hex, c_acc, sizeof(c_acc));
    format_hex_color(cfg.value_hex, c_val, sizeof(c_val));
    format_hex_color(cfg.bed_hex, c_bed, sizeof(c_bed));
    format_hex_color(cfg.bg_hex, c_bg, sizeof(c_bg));

    StaticJsonDocument<768> doc;
    doc["accent"]           = c_acc;
    doc["value"]            = c_val;
    doc["bed"]              = c_bed;
    doc["bg"]               = c_bg;
    doc["brightness"]       = cfg.brightness;
    doc["stale_brightness"] = cfg.stale_brightness;
    doc["rotation"]         = legacy_rotation_id(cfg.rotation_deg);
    doc["rotation_deg"]     = cfg.rotation_deg;
    doc["default_page"]     = cfg.default_page;
    doc["use_gifs"]         = cfg.use_gifs;
    doc["print_gif"]        = cfg.print_gif;
    doc["gif_temps"]        = cfg.gif_temps;
    doc["sleep_min"]        = cfg.sleep_min;
    doc["sleep_brightness"] = cfg.sleep_brightness;
    doc["complete_sec"]     = cfg.complete_sec;
    JsonObject pr = doc.createNestedObject("presets");
    JsonArray pla = pr.createNestedArray("pla");
    pla.add(cfg.pla_noz); pla.add(cfg.pla_bed);
    JsonArray petg = pr.createNestedArray("petg");
    petg.add(cfg.petg_noz); petg.add(cfg.petg_bed);
    JsonArray abs_a = pr.createNestedArray("abs");
    abs_a.add(cfg.abs_noz); abs_a.add(cfg.abs_bed);

    File f = LittleFS.open(CONFIG_PATH, "w");
    if (!f) {
        return false;
    }
    serializeJson(doc, f);
    f.flush();
    f.close();
    return true;
}

void device_config_handle_command(
    const char *json_str,
    DeviceConfig &cfg,
    bool &changed,
    bool &reboot_requested,
    char *reply_out,
    size_t reply_out_size
) {
    changed = false;
    reboot_requested = false;
    reply_out[0] = '\0';

    StaticJsonDocument<768> doc;
    if (deserializeJson(doc, json_str) || !doc.is<JsonObject>()) {
        format_cfg_reply(cfg, "err", false, reply_out, reply_out_size);
        return;
    }

    const char *op = doc["op"] | "get";
    if (strcmp(op, "get") == 0) {
        format_cfg_reply(cfg, "get", true, reply_out, reply_out_size);
        return;
    }
    if (strcmp(op, "reboot") == 0) {
        reboot_requested = true;
        format_cfg_reply(cfg, "reboot", true, reply_out, reply_out_size);
        return;
    }
    if (strcmp(op, "factory_reset") == 0) {
        if (gif_manager_ready()) {
            File dir = LittleFS.open("/gifs");
            if (dir && dir.isDirectory()) {
                File entry = dir.openNextFile();
                while (entry) {
                    String p = String(entry.path());
                    entry.close();
                    if (p.length() > 0) {
                        LittleFS.remove(p);
                    }
                    entry = dir.openNextFile();
                }
                dir.close();
            }
            if (LittleFS.exists(CONFIG_PATH)) {
                LittleFS.remove(CONFIG_PATH);
            }
            gif_manager_refresh_cache();
        }
        device_config_defaults(cfg);
        device_config_save(cfg);
        changed = true;
        reboot_requested = true;
        format_cfg_reply(cfg, "factory_reset", true, reply_out, reply_out_size);
        return;
    }
    if (strcmp(op, "reset") == 0) {
        device_config_defaults(cfg);
        bool saved = device_config_save(cfg);
        changed = true;
        format_cfg_reply(cfg, "reset", saved, reply_out, reply_out_size);
        return;
    }
    if (strcmp(op, "set") == 0) {
        apply_json_fields(doc.as<JsonObject>(), cfg);
        bool saved = device_config_save(cfg);
        changed = true;
        format_cfg_reply(cfg, "set", saved, reply_out, reply_out_size);
        return;
    }
    format_cfg_reply(cfg, op, false, reply_out, reply_out_size);
}
