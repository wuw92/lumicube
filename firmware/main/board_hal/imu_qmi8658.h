#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

bool imu_qmi8658_init(i2c_master_bus_handle_t bus);
/* sensitivity: 0=low, 1=med, 2=high */
bool imu_qmi8658_poll_tap(int64_t now_us, uint8_t sensitivity);
