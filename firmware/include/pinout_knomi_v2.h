#ifndef PINOUT_KNOMI_V2_H
#define PINOUT_KNOMI_V2_H

// Verified against BIGTREETECH Knomi V2.0-SCH.pdf (Rev V2.2) & bigtreetech/KNOMI
#define BOOT_PIN         0

// I2C0 (CST816S touch, LIS2DW12 IMU, U6 header)
#define I2C0_SPEED       100000
#define I2C0_SCL_PIN     1
#define I2C0_SDA_PIN     2

// GC9A01 240x240 round SPI TFT (write-only SPI)
// MISO (GPIO13) is wired on PCB but unused in firmware
#define GC9A01_MOSI_PIN  14
#define GC9A01_SCLK_PIN  18
#define GC9A01_CS_PIN    20
#define GC9A01_DC_PIN    19
#define GC9A01_RST_PIN   21

// AW9364 single-wire 16-step pulse backlight controller (NOT standard PWM)
#define LCD_BL_PIN       12

// CST816S capacitive touch controller
#define CST816S_IRQ_PIN  17
#define CST816S_RST_PIN  16

#endif  // PINOUT_KNOMI_V2_H
