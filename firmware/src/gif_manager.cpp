#include "gif_manager.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <ctype.h>
#include <esp32-hal-psram.h>
#include <mbedtls/base64.h>
#include <stdio.h>
#include <string.h>

#include "protocol.h"

namespace {

constexpr const char *GIF_DIR = "/gifs";
constexpr size_t MAX_GIF_BYTES = 2 * 1024 * 1024;  // 2 MB per GIF safety cap

constexpr size_t MAX_CACHED_SLOTS = 16;
char g_slot_cache[MAX_CACHED_SLOTS][24];
size_t g_slot_cache_count = 0;

bool g_fs_ready = false;
uint8_t *g_psram_buf = nullptr;
size_t g_psram_size = 0;
lv_img_dsc_t g_img_dsc;
char g_loaded_slot[24] = "";
uint32_t g_revision = 0;

// Active live-upload session state
struct UploadSession {
    bool active;
    char slot[24];
    char tmp_path[48];
    char final_path[48];
    File file;
    size_t expected_size;
    size_t received_size;
    uint32_t expected_chunk;
    uint16_t running_crc;
};

UploadSession g_up = {};

bool is_valid_slot_name(const char *name) {
    if (!name || name[0] == '\0') return false;
    size_t len = strlen(name);
    if (len > 20) return false;
    for (size_t i = 0; i < len; ++i) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

uint16_t crc16_update(uint16_t crc, const uint8_t *data, size_t len) {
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

void abort_upload() {
    if (g_up.active) {
        if (g_up.file) {
            g_up.file.close();
        }
        if (g_up.tmp_path[0] != '\0' && LittleFS.exists(g_up.tmp_path)) {
            LittleFS.remove(g_up.tmp_path);
        }
        g_up.active = false;
        g_up.slot[0] = '\0';
        g_up.tmp_path[0] = '\0';
        g_up.final_path[0] = '\0';
    }
}

void format_reply(const char *json_body, char *out, size_t out_size) {
    char frame_body[1088];
    int n = snprintf(frame_body, sizeof(frame_body), "@K1GR,%s", json_body);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(frame_body)) {
        out[0] = '\0';
        return;
    }
    uint16_t crc = protocol_crc16_ccitt(reinterpret_cast<const uint8_t *>(frame_body), static_cast<size_t>(n));
    snprintf(out, out_size, "%s*%04X\n", frame_body, crc);
}

void make_slot_path(const char *slot, const char *ext, char *out, size_t out_size) {
    snprintf(out, out_size, "%s/%s.%s", GIF_DIR, slot, ext);
}

}  // namespace

void gif_manager_refresh_cache() {
    g_slot_cache_count = 0;
    if (!g_fs_ready) return;
    File dir = LittleFS.open(GIF_DIR);
    if (!dir || !dir.isDirectory()) return;
    File entry = dir.openNextFile();
    while (entry && g_slot_cache_count < MAX_CACHED_SLOTS) {
        if (!entry.isDirectory()) {
            const char *full = entry.name();
            const char *slash = strrchr(full, '/');
            const char *base = slash ? (slash + 1) : full;
            const size_t blen = strlen(base);
            if (blen > 4 && strcmp(base + blen - 4, ".gif") == 0) {
                const size_t copy_len = (blen - 4 < 23) ? (blen - 4) : 23;
                memcpy(g_slot_cache[g_slot_cache_count], base, copy_len);
                g_slot_cache[g_slot_cache_count][copy_len] = '\0';
                g_slot_cache_count++;
            }
        }
        entry.close();
        entry = dir.openNextFile();
    }
    dir.close();
}

bool gif_manager_init() {
    // Mount the existing 6.875 MB "spiffs" partition from spiffs_16MB.csv as LittleFS
    if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
        g_fs_ready = false;
        return false;
    }
    if (!LittleFS.exists(GIF_DIR)) {
        LittleFS.mkdir(GIF_DIR);
    }
    g_fs_ready = true;
    gif_manager_refresh_cache();
    return true;
}

bool gif_manager_ready() {
    return g_fs_ready;
}

bool gif_manager_is_uploading() {
    return g_up.active;
}

void gif_manager_upload_progress(uint32_t &done, uint32_t &total, char *slot_out, size_t slot_out_size) {
    done = static_cast<uint32_t>(g_up.received_size);
    total = static_cast<uint32_t>(g_up.expected_size);
    if (slot_out && slot_out_size > 0) {
        strncpy(slot_out, g_up.slot, slot_out_size - 1);
        slot_out[slot_out_size - 1] = '\0';
    }
}

void gif_manager_storage_stats(uint32_t &used_kb, uint32_t &total_kb, uint16_t &file_count) {
    used_kb = 0;
    total_kb = 0;
    file_count = 0;
    if (!g_fs_ready) return;
    used_kb = static_cast<uint32_t>(LittleFS.usedBytes() / 1024U);
    total_kb = static_cast<uint32_t>(LittleFS.totalBytes() / 1024U);
    File dir = LittleFS.open(GIF_DIR);
    if (dir && dir.isDirectory()) {
        File entry = dir.openNextFile();
        while (entry) {
            if (!entry.isDirectory()) {
                const char *nm = entry.name();
                if (nm && strstr(nm, ".gif") != nullptr) {
                    file_count++;
                }
            }
            entry.close();
            entry = dir.openNextFile();
        }
        dir.close();
    }
}

bool gif_manager_has_slot(const char *slot) {
    if (!g_fs_ready || !is_valid_slot_name(slot)) return false;
    for (size_t i = 0; i < g_slot_cache_count; ++i) {
        if (strcmp(g_slot_cache[i], slot) == 0) return true;
    }
    return false;
}

void gif_manager_unload() {
    if (g_psram_buf) {
        free(g_psram_buf);
        g_psram_buf = nullptr;
    }
    g_psram_size = 0;
    g_loaded_slot[0] = '\0';
    memset(&g_img_dsc, 0, sizeof(g_img_dsc));
}

const char *gif_manager_loaded_slot() {
    return g_loaded_slot;
}

uint32_t gif_manager_revision() {
    return g_revision;
}

const lv_img_dsc_t *gif_manager_load_slot(const char *slot) {
    if (!g_fs_ready || !is_valid_slot_name(slot)) {
        return nullptr;
    }
    if (g_psram_buf && strcmp(g_loaded_slot, slot) == 0) {
        return &g_img_dsc;
    }

    char path[48];
    make_slot_path(slot, "gif", path, sizeof(path));
    if (!LittleFS.exists(path)) {
        return nullptr;
    }

    File f = LittleFS.open(path, "r");
    if (!f) {
        return nullptr;
    }
    const size_t sz = f.size();
    if (sz < 14 || sz > MAX_GIF_BYTES) {
        f.close();
        return nullptr;
    }

    uint8_t *buf = static_cast<uint8_t *>(ps_malloc(sz));
    if (!buf) {
        f.close();
        return nullptr;
    }

    const size_t rd = f.read(buf, sz);
    f.close();

    // Verify GIF89a header + Global Color Table (strictly required by LVGL gifdec)
    if (rd != sz || sz < 13 || memcmp(buf, "GIF89a", 6) != 0 || !(buf[10] & 0x80)) {
        free(buf);
        return nullptr;
    }

    gif_manager_unload();
    g_psram_buf = buf;
    g_psram_size = sz;
    strncpy(g_loaded_slot, slot, sizeof(g_loaded_slot) - 1);
    g_loaded_slot[sizeof(g_loaded_slot) - 1] = '\0';

    memset(&g_img_dsc, 0, sizeof(g_img_dsc));
    g_img_dsc.header.cf = LV_IMG_CF_RAW;
    g_img_dsc.data_size = static_cast<uint32_t>(g_psram_size);
    g_img_dsc.data = g_psram_buf;
    return &g_img_dsc;
}

void gif_manager_handle_command(const char *json_str, char *reply_out, size_t reply_out_size) {
    reply_out[0] = '\0';
    if (!g_fs_ready) {
        format_reply("{\"ok\":0,\"err\":\"fs_not_ready\"}", reply_out, reply_out_size);
        return;
    }

    StaticJsonDocument<1536> doc;
    if (deserializeJson(doc, json_str) || !doc.is<JsonObject>()) {
        format_reply("{\"ok\":0,\"err\":\"bad_json\"}", reply_out, reply_out_size);
        return;
    }

    const char *op = doc["op"] | "";

    if (strcmp(op, "list") == 0) {
        StaticJsonDocument<2048> resp;
        resp["op"] = "list";
        resp["ok"] = 1;
        resp["total"] = static_cast<uint32_t>(LittleFS.totalBytes());
        resp["used"] = static_cast<uint32_t>(LittleFS.usedBytes());
        resp["psram"] = static_cast<uint32_t>(ESP.getPsramSize());
        JsonArray files = resp.createNestedArray("files");

        File dir = LittleFS.open(GIF_DIR);
        if (dir && dir.isDirectory()) {
            File entry = dir.openNextFile();
            while (entry) {
                if (!entry.isDirectory()) {
                    const char *full = entry.name();
                    const char *slash = strrchr(full, '/');
                    const char *base = slash ? (slash + 1) : full;
                    const size_t blen = strlen(base);
                    if (blen > 4 && strcmp(base + blen - 4, ".gif") == 0) {
                        char slot[24];
                        const size_t copy_len = (blen - 4 < sizeof(slot) - 1) ? (blen - 4) : (sizeof(slot) - 1);
                        memcpy(slot, base, copy_len);
                        slot[copy_len] = '\0';
                        JsonObject fo = files.createNestedObject();
                        fo["n"] = slot;
                        fo["s"] = static_cast<uint32_t>(entry.size());
                    }
                }
                entry.close();
                entry = dir.openNextFile();
            }
            dir.close();
        }
        char body[1024];
        serializeJson(resp, body, sizeof(body));
        format_reply(body, reply_out, reply_out_size);
        return;
    }

    if (strcmp(op, "del") == 0) {
        const char *slot = doc["n"] | "";
        if (!is_valid_slot_name(slot)) {
            format_reply("{\"op\":\"del\",\"ok\":0,\"err\":\"bad_name\"}", reply_out, reply_out_size);
            return;
        }
        abort_upload();
        if (strcmp(g_loaded_slot, slot) == 0) {
            gif_manager_unload();
        }
        char path[48];
        make_slot_path(slot, "gif", path, sizeof(path));
        bool removed = !LittleFS.exists(path) || LittleFS.remove(path);
        gif_manager_refresh_cache();
        g_revision++;
        char body[128];
        snprintf(body, sizeof(body), "{\"op\":\"del\",\"ok\":%u,\"n\":\"%s\"}", removed ? 1U : 0U, slot);
        format_reply(body, reply_out, reply_out_size);
        return;
    }

    if (strcmp(op, "put") == 0) {
        const char *slot = doc["n"] | "";
        const size_t sz = doc["s"] | 0U;
        if (!is_valid_slot_name(slot) || sz < 14 || sz > MAX_GIF_BYTES) {
            format_reply("{\"op\":\"put\",\"ok\":0,\"err\":\"bad_args\"}", reply_out, reply_out_size);
            return;
        }
        abort_upload();

        if (!LittleFS.exists(GIF_DIR)) {
            LittleFS.mkdir(GIF_DIR);
        }
        make_slot_path(slot, "tmp", g_up.tmp_path, sizeof(g_up.tmp_path));
        make_slot_path(slot, "gif", g_up.final_path, sizeof(g_up.final_path));
        if (LittleFS.exists(g_up.tmp_path)) {
            LittleFS.remove(g_up.tmp_path);
        }

        g_up.file = LittleFS.open(g_up.tmp_path, "w");
        if (!g_up.file) {
            format_reply("{\"op\":\"put\",\"ok\":0,\"err\":\"open_fail\"}", reply_out, reply_out_size);
            return;
        }
        strncpy(g_up.slot, slot, sizeof(g_up.slot) - 1);
        g_up.slot[sizeof(g_up.slot) - 1] = '\0';
        g_up.expected_size = sz;
        g_up.received_size = 0;
        g_up.expected_chunk = 0;
        g_up.running_crc = 0xFFFF;
        g_up.active = true;

        char body[128];
        snprintf(body, sizeof(body), "{\"op\":\"put\",\"ok\":1,\"n\":\"%s\"}", slot);
        format_reply(body, reply_out, reply_out_size);
        return;
    }

    if (strcmp(op, "data") == 0) {
        if (!g_up.active) {
            format_reply("{\"op\":\"data\",\"ok\":0,\"err\":\"no_session\"}", reply_out, reply_out_size);
            return;
        }
        const uint32_t idx = doc["i"] | 0xFFFFFFFFU;
        const char *b64 = doc["d"] | "";
        if (b64[0] == '\0') {
            format_reply("{\"op\":\"data\",\"ok\":0,\"err\":\"empty_chunk\"}", reply_out, reply_out_size);
            return;
        }
        // Idempotent retry: if host retransmitted the previous chunk after a missed ACK, re-ACK cleanly
        if (g_up.expected_chunk > 0 && idx == (g_up.expected_chunk - 1)) {
            char body[96];
            snprintf(body, sizeof(body), "{\"op\":\"data\",\"ok\":1,\"i\":%lu}", static_cast<unsigned long>(idx));
            format_reply(body, reply_out, reply_out_size);
            return;
        }
        if (idx != g_up.expected_chunk) {
            char body[128];
            snprintf(body, sizeof(body), "{\"op\":\"data\",\"ok\":0,\"err\":\"bad_seq\",\"exp\":%lu}", static_cast<unsigned long>(g_up.expected_chunk));
            format_reply(body, reply_out, reply_out_size);
            return;
        }

        uint8_t decoded[900];
        size_t out_len = 0;
        const int rc = mbedtls_base64_decode(
            decoded,
            sizeof(decoded),
            &out_len,
            reinterpret_cast<const unsigned char *>(b64),
            strlen(b64)
        );
        if (rc != 0 || out_len == 0 || (g_up.received_size + out_len) > g_up.expected_size) {
            abort_upload();
            format_reply("{\"op\":\"data\",\"ok\":0,\"err\":\"decode_or_overflow\"}", reply_out, reply_out_size);
            return;
        }

        const size_t wr = g_up.file.write(decoded, out_len);
        if (wr != out_len) {
            abort_upload();
            format_reply("{\"op\":\"data\",\"ok\":0,\"err\":\"write_fail\"}", reply_out, reply_out_size);
            return;
        }

        g_up.running_crc = crc16_update(g_up.running_crc, decoded, out_len);
        g_up.received_size += out_len;
        g_up.expected_chunk++;

        char body[96];
        snprintf(body, sizeof(body), "{\"op\":\"data\",\"ok\":1,\"i\":%lu}", static_cast<unsigned long>(idx));
        format_reply(body, reply_out, reply_out_size);
        return;
    }

    if (strcmp(op, "end") == 0) {
        if (!g_up.active) {
            format_reply("{\"op\":\"end\",\"ok\":0,\"err\":\"no_session\"}", reply_out, reply_out_size);
            return;
        }
        const char *want_crc_hex = doc["crc"] | "";
        char calc_hex[8];
        snprintf(calc_hex, sizeof(calc_hex), "%04X", g_up.running_crc);

        if (g_up.received_size != g_up.expected_size || strcasecmp(want_crc_hex, calc_hex) != 0) {
            char body[160];
            snprintf(
                body,
                sizeof(body),
                "{\"op\":\"end\",\"ok\":0,\"err\":\"verify_fail\",\"got\":%u,\"exp\":%u,\"crc\":\"%s\"}",
                static_cast<unsigned>(g_up.received_size),
                static_cast<unsigned>(g_up.expected_size),
                calc_hex
            );
            abort_upload();
            format_reply(body, reply_out, reply_out_size);
            return;
        }

        g_up.file.flush();
        g_up.file.close();

        // Replace target slot atomically
        if (strcmp(g_loaded_slot, g_up.slot) == 0) {
            gif_manager_unload();
        }
        if (LittleFS.exists(g_up.final_path)) {
            LittleFS.remove(g_up.final_path);
        }
        const bool renamed = LittleFS.rename(g_up.tmp_path, g_up.final_path);
        char done_slot[24];
        strncpy(done_slot, g_up.slot, sizeof(done_slot) - 1);
        done_slot[sizeof(done_slot) - 1] = '\0';
        const size_t final_sz = g_up.received_size;
        g_up.active = false;

        if (!renamed) {
            format_reply("{\"op\":\"end\",\"ok\":0,\"err\":\"rename_fail\"}", reply_out, reply_out_size);
            return;
        }

        gif_manager_refresh_cache();
        g_revision++;
        char body[160];
        snprintf(
            body,
            sizeof(body),
            "{\"op\":\"end\",\"ok\":1,\"n\":\"%s\",\"s\":%u,\"crc\":\"%s\"}",
            done_slot,
            static_cast<unsigned>(final_sz),
            calc_hex
        );
        format_reply(body, reply_out, reply_out_size);
        return;
    }

    format_reply("{\"ok\":0,\"err\":\"unknown_op\"}", reply_out, reply_out_size);
}
