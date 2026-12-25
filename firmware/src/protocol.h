#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define KNOMI_FW_VERSION "0.9.13"
#define KNOMI_STALE_TIMEOUT_MS 3000U
#define KNOMI_MAX_FRAME_LEN 1536U

// Printer capability bitmask sent in `@K1` `caps` field
constexpr uint16_t KNOMI_CAP_CONTROL_ENABLED = (1U << 0);
constexpr uint16_t KNOMI_CAP_QGL             = (1U << 1);
constexpr uint16_t KNOMI_CAP_ZTILT           = (1U << 2);
constexpr uint16_t KNOMI_CAP_BED_MESH        = (1U << 3);
constexpr uint16_t KNOMI_CAP_CAN_EXTRUDE     = (1U << 4);
constexpr uint16_t KNOMI_CAP_LOAD_MACRO      = (1U << 5);
constexpr uint16_t KNOMI_CAP_UNLOAD_MACRO    = (1U << 6);
constexpr uint16_t KNOMI_CAP_CHAMBER_HEATER  = (1U << 7);

struct TelemetryState {
    bool has_data;
    uint32_t last_rx_ms;
    uint32_t seq;
    uint32_t ok_frames;
    uint32_t bad_frames;

    char print_state[16];     // standby, printing, paused, complete, cancelled, error, offline
    char klipper_state[16];   // ready, startup, shutdown, error, disconnected
    char activity[16];        // "", homing, probing, qgling, heating_nozzle, heating_bed (_KNOMI_STATUS)
    char filename[24];        // Shortened active print filename
    char host_url[32];        // Studio URL cached across frames (e.g. "kevin.local:6969")

    float nozzle_temp;
    float nozzle_target;
    float bed_temp;
    float bed_target;
    float chamber_temp;
    float chamber_target;
    bool  has_chamber;
    uint16_t caps;
    float progress;           // 0.0 .. 1.0
    uint32_t elapsed_sec;     // print_duration in seconds
    uint32_t remaining_sec;   // estimated remaining seconds (0 = unknown)
    uint16_t layer_cur;       // current layer (0 = unknown)
    uint16_t layer_tot;       // total layers (0 = unknown)
    int8_t   fan_pct;         // -1 = unknown, 0..100 = part cooling fan %
    float live_velocity;      // mm/s
    float live_extruder_vel;  // mm/s (signed)
    float max_accel;          // mm/s^2
    float filament_used;      // mm
    int8_t req_backlight;     // -1 = unchanged, 1..16 = override
};

enum class FrameKind : uint8_t {
    None = 0,
    Telemetry,     // @K1,{...}
    GifCommand,    // @K1G,{...}
    ConfigCommand, // @K1C,{...}
    ActionReply,   // @K1AR,{...}
};

void protocol_init(TelemetryState &state);
uint16_t protocol_crc16_ccitt(const uint8_t *data, size_t len);

// Feed bytes from UART0. Returns the validated FrameKind when a complete CRC-valid frame arrives.
// For GifCommand / ConfigCommand / ActionReply, `cmd_json_out` receives the null-terminated JSON payload.
FrameKind protocol_feed_byte(
    uint8_t byte,
    uint32_t now_ms,
    TelemetryState &state,
    char *cmd_json_out,
    size_t cmd_json_size
);

// Format a framed `@K1R,{...}*XXXX\n` heartbeat line into `out`.
size_t protocol_format_heartbeat(const TelemetryState &state, bool is_stale, uint32_t cfg_rev, char *out, size_t out_size);

// Format a framed `@K1A,{"id":...,"act":"...",...}*XXXX\n` display-to-host action request into `out`.
// `extra_fields` may be nullptr/empty or pre-formatted JSON key/value pairs without leading comma (e.g. `"heater":"extruder","target":210`).
size_t protocol_format_action(uint32_t id, const char *act, const char *extra_fields, char *out, size_t out_size);

#endif  // PROTOCOL_H
