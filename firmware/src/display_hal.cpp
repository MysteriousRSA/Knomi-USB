#include "display_hal.h"

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <lvgl.h>

#include "display_rotation.h"
#include "pinout_knomi_v2.h"

namespace {

TFT_eSPI g_tft = TFT_eSPI();
int8_t g_backlight_level = -1;
portMUX_TYPE g_bl_mux = portMUX_INITIALIZER_UNLOCKED;

// Single 240 x 60 internal SRAM strip buffer (28.8 KB, 4 strips per full frame)
// Paired with 80 MHz synchronous SPI FIFO pushColors (zero DMA double-init crash)
constexpr uint32_t DRAW_BUF_LINES = 60;
static lv_disp_draw_buf_t g_draw_buf;
static lv_color_t g_buf1[TFT_WIDTH * DRAW_BUF_LINES];
static lv_disp_drv_t g_disp_drv;
lv_color_t *g_frame = nullptr;
lv_color_t g_rotated_row[TFT_WIDTH];
bool g_rotate_in_software = false;
DisplayRotation g_rotation;

void flush_rotated_frame() {
    g_tft.startWrite();
    g_tft.setAddrWindow(0, 0, TFT_WIDTH, TFT_HEIGHT);
    for (int16_t y = 0; y < TFT_HEIGHT; ++y) {
        for (int16_t x = 0; x < TFT_WIDTH; ++x) {
            int16_t sx, sy;
            g_rotation.inverse_point(x, y, TFT_WIDTH, sx, sy);
            g_rotated_row[x].full = (sx >= 0 && sx < TFT_WIDTH && sy >= 0 && sy < TFT_HEIGHT)
                ? g_frame[sy * TFT_WIDTH + sx].full
                : 0;
        }
        g_tft.pushColors(&g_rotated_row[0].full, TFT_WIDTH, false);
    }
    g_tft.endWrite();
}

void disp_flush_cb(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
    const uint32_t w = static_cast<uint32_t>(area->x2 - area->x1 + 1);
    const uint32_t h = static_cast<uint32_t>(area->y2 - area->y1 + 1);

    if (g_rotate_in_software) {
        // LVGL only redraws invalidated regions. Keep the logical frame in PSRAM
        // and send the rotated frame once after all strips have been composited.
        for (uint32_t row = 0; row < h; ++row) {
            memcpy(g_frame + (area->y1 + row) * TFT_WIDTH + area->x1,
                   color_p + row * w, w * sizeof(lv_color_t));
        }
        if (lv_disp_flush_is_last(disp)) flush_rotated_frame();
        lv_disp_flush_ready(disp);
        return;
    }

    g_tft.startWrite();
    g_tft.setAddrWindow(area->x1, area->y1, w, h);
    // LV_COLOR_16_SWAP == 1 already produces big-endian SPI RGB565 (zero CPU swap)
    g_tft.pushColors(reinterpret_cast<uint16_t *>(&color_p->full), w * h, false);
    g_tft.endWrite();

    lv_disp_flush_ready(disp);
}

void backlight_init() {
    pinMode(LCD_BL_PIN, OUTPUT);
    digitalWrite(LCD_BL_PIN, LOW);
    delay(3);  // > 2.5 ms shuts down AW9364
    g_backlight_level = 0;
}

}  // namespace

void display_set_backlight(int8_t level) {
    if (level > 16) level = 16;
    if (level < 0) level = 0;
    if (g_backlight_level == level) return;

    if (level == 0) {
        digitalWrite(LCD_BL_PIN, LOW);
        delay(3);  // > 2.5 ms shutdown
        g_backlight_level = 0;
        return;
    }

    int8_t from = g_backlight_level;
    if (from <= 0) {
        digitalWrite(LCD_BL_PIN, HIGH);
        delayMicroseconds(25);  // > 20 us powers on at step 16
        from = 16;
    }

    if (from < level) {
        from += 16;
    }
    const int8_t pulses = from - level;

    if (pulses > 0) {
        portENTER_CRITICAL(&g_bl_mux);
        for (int8_t i = 0; i < pulses; ++i) {
            digitalWrite(LCD_BL_PIN, LOW);
            delayMicroseconds(1);
            digitalWrite(LCD_BL_PIN, HIGH);
            delayMicroseconds(1);
        }
        portEXIT_CRITICAL(&g_bl_mux);
    }

    g_backlight_level = level;
}

uint16_t display_set_rotation(uint16_t degrees) {
    if (degrees % 90 != 0 && !g_frame) {
        g_frame = static_cast<lv_color_t *>(ps_calloc(TFT_WIDTH * TFT_HEIGHT, sizeof(lv_color_t)));
    }
    g_rotate_in_software = degrees % 90 != 0 && g_frame != nullptr;
    if (g_rotate_in_software) g_rotation.set_remainder(degrees);
    g_tft.setRotation(degrees / 90);
    if (lv_scr_act()) {
        lv_obj_invalidate(lv_scr_act());
    }
    // If PSRAM allocation failed, keep touch aligned to the hardware quarter turn.
    return g_rotate_in_software ? degrees : (degrees / 90) * 90;
}

void display_hal_init() {
    g_tft.begin();
    g_tft.invertDisplay(1);  // Required for KNOMI V2 GC9A01 panel
    g_tft.setSwapBytes(false);
    g_tft.fillScreen(TFT_BLACK);

    backlight_init();
    delay(50);
    display_set_backlight(16);

    lv_init();
    lv_disp_draw_buf_init(&g_draw_buf, g_buf1, nullptr, TFT_WIDTH * DRAW_BUF_LINES);

    lv_disp_drv_init(&g_disp_drv);
    g_disp_drv.hor_res = TFT_WIDTH;
    g_disp_drv.ver_res = TFT_HEIGHT;
    g_disp_drv.flush_cb = disp_flush_cb;
    g_disp_drv.draw_buf = &g_draw_buf;
    lv_disp_drv_register(&g_disp_drv);
}
