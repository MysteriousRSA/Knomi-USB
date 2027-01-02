#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hardware/clocks.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"
#include "tusb.h"
#include "ws2812.pio.h"

enum { KEY_COUNT = 7, LED_PIN = 20, DEBOUNCE_MS = 50, HOLD_MS = 750, LINK_MS = 1200 };
static const uint8_t key_pins[KEY_COUNT] = {25, 26, 27, 19, 18, 13, 12};
static const char led_prefix[] = "HBB1 LED ";

typedef struct {
    bool raw;
    bool stable;
    bool armed;
    bool held;
    uint32_t changed_at;
    uint32_t pressed_at;
} key_state_t;

static key_state_t keys[KEY_COUNT];
static uint32_t colors[KEY_COUNT];
static uint led_sm;
static bool online;
static uint32_t last_poll;

static void show_colors(void) {
    for (size_t i = 0; i < KEY_COUNT; i++) {
        pio_sm_put_blocking(pio0, led_sm, colors[i]);
    }
}

static void init_leds(void) {
    uint offset = pio_add_program(pio0, &hbb_ws2812_program);
    led_sm = pio_claim_unused_sm(pio0, true);
    pio_gpio_init(pio0, LED_PIN);
    pio_sm_set_consecutive_pindirs(pio0, led_sm, LED_PIN, 1, true);
    pio_sm_config config = hbb_ws2812_program_get_default_config(offset);
    sm_config_set_sideset_pins(&config, LED_PIN);
    sm_config_set_out_shift(&config, false, true, 24);
    sm_config_set_clkdiv(&config, (float)clock_get_hz(clk_sys) / 8000000.0f);
    pio_sm_init(pio0, led_sm, offset, &config);
    pio_sm_set_enabled(pio0, led_sm, true);
    show_colors();
}

static void enter_katapult(void) {
    const volatile uint32_t *vectors = (const uint32_t *)0x10000100u;
    uint32_t stack = vectors[0];
    uint32_t signature = vectors[1] - 9;
    if (stack >= 0x20000000u && stack <= 0x20041ff8u && !(stack & 7u)
        && signature >= 0x10000100u && signature < 0x10004000u && !(signature & 7u)
        && *(const volatile uint64_t *)signature == UINT64_C(0x21746f6f426e6143)) {
        // Katapult reads its request word immediately above its initial stack.
        save_and_disable_interrupts();
        *(volatile uint64_t *)stack = UINT64_C(0x5984e3fa6ca1589b);
        __dsb();
        *(volatile uint32_t *)0xe000ed0cu = 0x05fa0004u; // Cortex-M AIRCR SYSRESETREQ
        for (;;) tight_loop_contents();
    }
    reset_usb_boot(0, 0);
}

void tud_cdc_line_coding_cb(uint8_t interface, const cdc_line_coding_t *coding) {
    (void)interface;
    if (coding->bit_rate == 1200) enter_katapult();
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static void process_line(const char *line, size_t length, uint32_t now) {
    if (length != sizeof(led_prefix) - 1 + 6 * KEY_COUNT
        || memcmp(line, led_prefix, sizeof(led_prefix) - 1)) return;

    const char *hex = line + sizeof(led_prefix) - 1;
    uint32_t next[KEY_COUNT];
    for (size_t i = 0; i < KEY_COUNT; i++) {
        uint32_t rgb = 0;
        for (size_t digit = 0; digit < 6; digit++) {
            int value = hex_digit(*hex++);
            if (value < 0) return;
            rgb = (rgb << 4) | (uint32_t)value;
        }
        next[i] = ((rgb & 0x00ff00u) << 16) | (rgb & 0xff0000u) | ((rgb & 0x0000ffu) << 8);
    }
    if (memcmp(colors, next, sizeof(colors))) {
        memcpy(colors, next, sizeof(colors));
        show_colors();
    }
    last_poll = now;
    online = true;
    puts("HBB1 READY");
}

static void read_serial(uint32_t now) {
    static char line[sizeof(led_prefix) - 1 + 6 * KEY_COUNT];
    static size_t length;
    static bool discard;
    for (size_t budget = 0; budget < 128; budget++) {
        int c = getchar_timeout_us(0);
        if (c < 0) break;
        if (c == '\n') {
            if (!discard) process_line(line, length, now);
            length = 0;
            discard = false;
        } else if (length == sizeof(line)) {
            discard = true;
        } else {
            line[length++] = (char)c;
        }
    }
}

static void scan_keys(uint32_t now) {
    for (size_t i = 0; i < KEY_COUNT; i++) {
        key_state_t *key = &keys[i];
        bool pressed = !gpio_get(key_pins[i]);
        if (pressed != key->raw) {
            key->raw = pressed;
            key->changed_at = now;
        }
        if (pressed != key->stable && now - key->changed_at >= DEBOUNCE_MS) {
            key->stable = pressed;
            if (pressed) {
                key->pressed_at = now;
                key->armed = online;
                key->held = false;
                if (key->armed) printf("HBB1 %u press\n", (unsigned)i + 1);
            } else if (key->armed) {
                printf("HBB1 %u release\n", (unsigned)i + 1);
                key->armed = false;
            }
        }
        if (key->armed && pressed && !key->held && now - key->pressed_at >= HOLD_MS) {
            key->held = true;
            printf("HBB1 %u hold\n", (unsigned)i + 1);
        }
    }
}

int main(void) {
    init_leds();
    for (size_t i = 0; i < KEY_COUNT; i++) {
        gpio_init(key_pins[i]);
        gpio_pull_up(key_pins[i]);
        keys[i].raw = keys[i].stable = !gpio_get(key_pins[i]);
    }
    stdio_init_all();
    for (;;) {
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (online && now - last_poll >= LINK_MS) {
            online = false;
            for (size_t i = 0; i < KEY_COUNT; i++) keys[i].armed = false;
            memset(colors, 0, sizeof(colors));
            show_colors();
        }
        read_serial(now);
        scan_keys(now);
        sleep_ms(1);
    }
}
