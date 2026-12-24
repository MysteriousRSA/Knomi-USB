#ifndef TFT_SETUP_H
#define TFT_SETUP_H

#include "pinout_knomi_v2.h"

#define USER_SETUP_LOADED 1
#define DISABLE_ALL_LIBRARY_WARNINGS
#define USER_SETUP_ID 46

#define GC9A01_DRIVER
#define TFT_WIDTH  240
#define TFT_HEIGHT 240

// Write-only SPI to GC9A01 (MISO GPIO13 omitted)
#define TFT_MOSI GC9A01_MOSI_PIN
#define TFT_SCLK GC9A01_SCLK_PIN
#define TFT_CS   GC9A01_CS_PIN
#define TFT_DC   GC9A01_DC_PIN
#define TFT_RST  GC9A01_RST_PIN

// Matches bigtreetech/KNOMI: TFT_INVERSION_OFF here + tft.invertDisplay(1) in init
#define TFT_INVERSION_OFF

#define SPI_FREQUENCY      80000000
#define SPI_READ_FREQUENCY 5000000

#endif  // TFT_SETUP_H
