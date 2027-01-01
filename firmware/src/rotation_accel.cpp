#include "rotation_accel.h"

#include <Wire.h>

namespace {

constexpr uint8_t ADDRESS = 0x19;
constexpr uint8_t WHO_AM_I = 0x0F;
constexpr uint8_t CTRL1 = 0x20;
constexpr uint8_t CTRL2 = 0x21;
constexpr uint8_t STATUS_REG = 0x27;
constexpr uint8_t OUT_X_L = 0x28;

bool read_registers(uint8_t reg, uint8_t *data, uint8_t length) {
    Wire.beginTransmission(ADDRESS);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(ADDRESS, length) != length) return false;
    for (uint8_t i = 0; i < length; ++i) data[i] = Wire.read();
    return true;
}

bool write_register(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(ADDRESS);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

float read_axis(const uint8_t *bytes) {
    // At ±2 g in high-performance mode, 1 g is about 16384 left-aligned counts.
    const int16_t raw = static_cast<int16_t>(bytes[0] | (bytes[1] << 8));
    return raw / 16384.0f;
}

}  // namespace

bool rotation_accel_start() {
    uint8_t id;
    if (!read_registers(WHO_AM_I, &id, 1) || id != 0x44) return false;
    return write_register(CTRL2, 0x0C) &&  // Block data update + address auto-increment.
           write_register(CTRL1, 0x44);   // 50 Hz, high-performance mode.
}

bool rotation_accel_read(Acceleration &sample) {
    uint8_t status;
    uint8_t data[6];
    if (!read_registers(STATUS_REG, &status, 1) || !(status & 1U) ||
        !read_registers(OUT_X_L, data, sizeof(data))) return false;

    // Map LIS2DW12 axes to right and up in the display's native orientation.
    // A stationary upright screen measures about -1 g on the sensor's Y axis.
    sample = {read_axis(data), -read_axis(data + 2), read_axis(data + 4)};
    return true;
}

void rotation_accel_stop() {
    write_register(CTRL1, 0);
}
