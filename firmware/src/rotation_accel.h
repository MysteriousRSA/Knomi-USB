#pragma once

#include "rotation_calibration.h"

// Runs on the touch I2C bus, which must already be initialized.
bool rotation_accel_start();
bool rotation_accel_read(Acceleration &sample);
void rotation_accel_stop();
