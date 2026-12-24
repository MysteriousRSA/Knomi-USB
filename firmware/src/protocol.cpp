#include "protocol.h"

#include <ArduinoJson.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

char g_rx_buf[KNOMI_MAX_FRAME_LEN];
size_t g_rx_len = 0;
bool g_rx_overflow = false;

bool parse_hex16(const char *s, uint16_t &out_val) {
    if (!s || strlen(s) != 4) {
        return false;
    }
    uint16_t val = 0;
    for (int i = 0; i < 4; ++i) {
        char c = s[i];
        uint8_t nib = 0;
        if (c >= '0' && c <= '9') {
            nib = static_cast<uint8_t>(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            nib = static_cast<uint8_t>(c - 'A' + 10);
        } else if (c >= 'a' && c <= 'f') {
            nib = static_cast<uint8_t>(c - 'a' + 10);
        } else {
            return false;
        }
        val = static_cast<uint16_t>((val << 4) | nib);
    }
    out_val = val;
    return true;
}

void copy_str_field(const char *src, char *dst, size_t dst_size, const char *fallback) {
    const char *use = (src && src[0] != '\0') ? src : fallback;
    strncpy(dst, use, dst_size - 1);
    dst[dst_size - 1] = '\0';
}

FrameKind process_line(
    char *line,
    size_t len,
    uint32_t now_ms,
    TelemetryState &state,
    char *cmd_json_out,
    size_t cmd_json_size
) {
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) {
        line[--len] = '\0';
    }
    if (len == 0) {
        return FrameKind::None;
    }

    // Find start of any @K1 frame (@K1, / @K1G, / @K1C, / @K1AR,)
    char *start = strstr(line, "@K1");
    if (!start) {
        return FrameKind::None;
    }

    FrameKind kind = FrameKind::None;
    size_t prefix_len = 0;
    if (strncmp(start, "@K1,", 4) == 0) {
        kind = FrameKind::Telemetry;
        prefix_len = 4;
    } else if (strncmp(start, "@K1G,", 5) == 0) {
        kind = FrameKind::GifCommand;
        prefix_len = 5;
    } else if (strncmp(start, "@K1C,", 5) == 0) {
        kind = FrameKind::ConfigCommand;
        prefix_len = 5;
    } else if (strncmp(start, "@K1AR,", 6) == 0) {
        kind = FrameKind::ActionReply;
        prefix_len = 6;
    } else {
        return FrameKind::None;
    }

    char *star = strrchr(start, '*');
    if (!star || star <= start + prefix_len) {
        state.bad_frames++;
        return FrameKind::None;
    }

    uint16_t rx_crc = 0;
    if (!parse_hex16(star + 1, rx_crc)) {
        state.bad_frames++;
        return FrameKind::None;
    }

    const size_t crc_len = static_cast<size_t>(star - start);
    const uint16_t calc_crc = protocol_crc16_ccitt(reinterpret_cast<const uint8_t *>(start), crc_len);
    if (calc_crc != rx_crc) {
        state.bad_frames++;
        return FrameKind::None;
    }

    *star = '\0';
    const char *json_str = start + prefix_len;

    if (kind == FrameKind::GifCommand || kind == FrameKind::ConfigCommand || kind == FrameKind::ActionReply) {
        if (cmd_json_out && cmd_json_size > 0) {
            strncpy(cmd_json_out, json_str, cmd_json_size - 1);
            cmd_json_out[cmd_json_size - 1] = '\0';
        }
        return kind;
    }

    StaticJsonDocument<768> doc;
    DeserializationError err = deserializeJson(doc, json_str);
    if (err || !doc.is<JsonObject>()) {
        state.bad_frames++;
        return FrameKind::None;
    }

    state.seq = doc["seq"] | state.seq;
    copy_str_field(doc["st"]  | "", state.print_state, sizeof(state.print_state), "standby");
    copy_str_field(doc["ks"]  | "", state.klipper_state, sizeof(state.klipper_state), "ready");
    copy_str_field(doc["act"] | "", state.activity, sizeof(state.activity), "");
    copy_str_field(doc["fn"]  | "", state.filename, sizeof(state.filename), "");
    if (doc.containsKey("host")) {
        copy_str_field(doc["host"] | "", state.host_url, sizeof(state.host_url), state.host_url);
    }

    state.nozzle_temp       = doc["nt"]  | state.nozzle_temp;
    state.nozzle_target     = doc["ntg"] | 0.0f;
    state.bed_temp          = doc["bt"]  | state.bed_temp;
    state.bed_target        = doc["btg"] | 0.0f;
    if (doc.containsKey("ct")) {
        state.has_chamber   = true;
        state.chamber_temp  = doc["ct"].as<float>();
        state.chamber_target = doc["ctg"] | 0.0f;
    } else {
        state.has_chamber   = false;
        state.chamber_temp  = 0.0f;
        state.chamber_target = 0.0f;
    }
    state.caps              = doc["caps"] | state.caps;
    state.progress          = doc["pr"]   | 0.0f;
    state.elapsed_sec       = doc["et"]   | 0U;
    state.remaining_sec     = doc["rem"]  | 0U;
    state.layer_cur         = doc["ly"]   | 0U;
    state.layer_tot         = doc["lt"]   | 0U;
    if (doc.containsKey("fan")) {
        int f = doc["fan"].as<int>();
        if (f < 0) f = 0;
        if (f > 100) f = 100;
        state.fan_pct = static_cast<int8_t>(f);
    } else {
        state.fan_pct = -1;
    }
    state.live_velocity     = doc["v"]   | 0.0f;
    state.live_extruder_vel = doc["ev"]  | 0.0f;
    state.max_accel         = doc["a"]   | 0.0f;
    state.filament_used     = doc["fu"]  | state.filament_used;

    if (state.progress < 0.0f) state.progress = 0.0f;
    if (state.progress > 1.0f) state.progress = 1.0f;

    if (doc.containsKey("bl")) {
        int bl = doc["bl"].as<int>();
        if (bl < 1) bl = 1;
        if (bl > 16) bl = 16;
        state.req_backlight = static_cast<int8_t>(bl);
    } else {
        state.req_backlight = -1;
    }

    state.has_data = true;
    state.last_rx_ms = now_ms;
    state.ok_frames++;
    return FrameKind::Telemetry;
}

}  // namespace

void protocol_init(TelemetryState &state) {
    memset(&state, 0, sizeof(state));
    strncpy(state.print_state, "offline", sizeof(state.print_state) - 1);
    strncpy(state.klipper_state, "disconnected", sizeof(state.klipper_state) - 1);
    state.activity[0] = '\0';
    state.filename[0] = '\0';
    state.host_url[0] = '\0';
    state.fan_pct = -1;
    state.req_backlight = -1;
    g_rx_len = 0;
    g_rx_overflow = false;
}

uint16_t protocol_crc16_ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x8000) {
                crc = static_cast<uint16_t>((crc << 1) ^ 0x1021);
            } else {
                crc = static_cast<uint16_t>(crc << 1);
            }
        }
    }
    return crc;
}

FrameKind protocol_feed_byte(
    uint8_t byte,
    uint32_t now_ms,
    TelemetryState &state,
    char *cmd_json_out,
    size_t cmd_json_size
) {
    if (byte == '\n') {
        FrameKind res = FrameKind::None;
        if (!g_rx_overflow && g_rx_len > 0) {
            g_rx_buf[g_rx_len] = '\0';
            res = process_line(g_rx_buf, g_rx_len, now_ms, state, cmd_json_out, cmd_json_size);
        } else if (g_rx_overflow) {
            state.bad_frames++;
        }
        g_rx_len = 0;
        g_rx_overflow = false;
        return res;
    }

    if (g_rx_overflow) {
        return FrameKind::None;
    }

    if (g_rx_len + 1 >= KNOMI_MAX_FRAME_LEN) {
        g_rx_overflow = true;
        return FrameKind::None;
    }

    g_rx_buf[g_rx_len++] = static_cast<char>(byte);
    return FrameKind::None;
}

size_t protocol_format_heartbeat(const TelemetryState &state, bool is_stale, uint32_t cfg_rev, char *out, size_t out_size) {
    char body[192];
    int n = snprintf(
        body,
        sizeof(body),
        "@K1R,{\"fw\":\"%s\",\"seq\":%lu,\"ok\":%lu,\"bad\":%lu,\"stale\":%u,\"cr\":%lu}",
        KNOMI_FW_VERSION,
        static_cast<unsigned long>(state.seq),
        static_cast<unsigned long>(state.ok_frames),
        static_cast<unsigned long>(state.bad_frames),
        is_stale ? 1U : 0U,
        static_cast<unsigned long>(cfg_rev)
    );
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(body)) {
        return 0;
    }
    uint16_t crc = protocol_crc16_ccitt(reinterpret_cast<const uint8_t *>(body), static_cast<size_t>(n));
    int total = snprintf(out, out_size, "%s*%04X\n", body, crc);
    if (total <= 0 || static_cast<size_t>(total) >= out_size) {
        return 0;
    }
    return static_cast<size_t>(total);
}

size_t protocol_format_action(uint32_t id, const char *act, const char *extra_fields, char *out, size_t out_size) {
    if (!act || act[0] == '\0' || !out || out_size < 32) {
        return 0;
    }
    char body[240];
    int n = 0;
    if (extra_fields && extra_fields[0] != '\0') {
        n = snprintf(
            body,
            sizeof(body),
            "@K1A,{\"id\":%lu,\"act\":\"%s\",%s}",
            static_cast<unsigned long>(id),
            act,
            extra_fields
        );
    } else {
        n = snprintf(
            body,
            sizeof(body),
            "@K1A,{\"id\":%lu,\"act\":\"%s\"}",
            static_cast<unsigned long>(id),
            act
        );
    }
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(body)) {
        return 0;
    }
    uint16_t crc = protocol_crc16_ccitt(reinterpret_cast<const uint8_t *>(body), static_cast<size_t>(n));
    int total = snprintf(out, out_size, "%s*%04X\n", body, crc);
    if (total <= 0 || static_cast<size_t>(total) >= out_size) {
        return 0;
    }
    return static_cast<size_t>(total);
}
