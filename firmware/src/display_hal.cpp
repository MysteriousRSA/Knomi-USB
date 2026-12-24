#include "display_hal.h"

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <lvgl.h>

#include "pinout_knomi_v2.h"

namespace {

TFT_eSPI g_tft = TFT_eSPI();
int8_t g_backlight_level = -1;
portMUX_TYPE g_bl_mux = portMUX_INITIALIZER_UNLOCKED;

// Dual 240 x 40 internal DMA-capable SRAM strip buffers (~19.2 KB each, <32767 px DMA cap)
// Lets LVGL render the next strip in parallel with 80 MHz SPI DMA transfers
constexpr uint32_t DRAW_BUF_LINES = 40;
static lv_disp_draw_buf_t g_draw_buf;
static DMA_ATTR lv_color_t g_buf1[TFT_WIDTH * DRAW_BUF_LINES];
static DMA_ATTR lv_color_t g_buf2[TFT_WIDTH * DRAW_BUF_LINES];
static lv_disp_drv_t g_disp_drv;
static bool g_dma_ok = false;
static bool g_dma_active = false;

inline void wait_dma_end() {
    if (g_dma_active) {
        g_tft.dmaWait();
        g_tft.endWrite();
        g_dma_active = false;
    }
}

void disp_flush_cb(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
    const uint32_t w = static_cast<uint32_t>(area->x2 - area->x1 + 1);
    const uint32_t h = static_cast<uint32_t>(area->y2 - area->y1 + 1);
    const uint32_t len = w * h;

    if (g_dma_ok) {
        wait_dma_end();
        g_tft.startWrite();
        g_tft.setAddrWindow(area->x1, area->y1, w, h);
        // LV_COLOR_16_SWAP == 1 already produces big-endian SPI RGB565 (zero CPU swap)
        g_tft.pushPixelsDMA(reinterpret_cast<uint16_t *>(&color_p->full), len);
        g_dma_active = true;
    } else {
        g_tft.startWrite();
        g_tft.setAddrWindow(area->x1, area->y1, w, h);
        g_tft.pushColors(reinterpret_cast<uint16_t *>(&color_p->full), len, false);
        g_tft.endWrite();
    }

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

void display_set_rotation(uint8_t rot) {
    wait_dma_end();
    g_tft.setRotation(rot & 3U);
    if (lv_scr_act()) {
        lv_obj_invalidate(lv_scr_act());
    }
}

void display_hal_init() {
    g_tft.begin();
    g_tft.invertDisplay(1);  // Required for KNOMI V2 GC9A01 panel
    g_tft.setSwapBytes(false);
    g_tft.fillScreen(TFT_BLACK);
    g_dma_ok = g_tft.initDMA(false);

    backlight_init();
    delay(50);
    display_set_backlight(16);

    lv_init();
    lv_disp_draw_buf_init(&g_draw_buf, g_buf1, g_buf2, TFT_WIDTH * DRAW_BUF_LINES);

    lv_disp_drv_init(&g_disp_drv);
    g_disp_drv.hor_res = TFT_WIDTH;
    g_disp_drv.ver_res = TFT_HEIGHT;
    g_disp_drv.flush_cb = disp_flush_cb;
    g_disp_drv.draw_buf = &g_draw_buf;
    lv_disp_drv_register(&g_disp_drv);
}
