#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define KNOMI_FW_VERSION "0.2.0"
#define KNOMI_STALE_TIMEOUT_MS 1500U
#define KNOMI_MAX_FRAME_LEN 512U

struct TelemetryState {
    bool has_data;
    uint32_t last_rx_ms;
    uint32_t seq;
    uint32_t ok_frames;
    uint32_t bad_frames;

    char print_state[16];     // standby, printing, paused, complete, cancelled, error, offline
    char klipper_state[16];   // ready, startup, shutdown, error, disconnected

    float nozzle_temp;
    float nozzle_target;
    float bed_temp;
    float bed_target;
    float progress;           // 0.0 .. 1.0
    float live_velocity;      // mm/s
    float live_extruder_vel;  // mm/s (signed)
    float max_accel;          // mm/s^2
    float filament_used;      // mm
    int8_t req_backlight;     // -1 = unchanged, 1..16 = override
};

void protocol_init(TelemetryState &state);
uint16_t protocol_crc16_ccitt(const uint8_t *data, size_t len);

// Feed bytes from UART0. Returns true when a valid telemetry frame updated `state`.
bool protocol_feed_byte(uint8_t byte, uint32_t now_ms, TelemetryState &state);

// Format a framed `@K1R,{...}*XXXX\n` heartbeat line into `out`.
size_t protocol_format_heartbeat(const TelemetryState &state, bool is_stale, char *out, size_t out_size);

#endif  // PROTOCOL_H
