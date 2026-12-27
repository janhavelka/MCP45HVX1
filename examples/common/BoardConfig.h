/**
 * @file BoardConfig.h
 * @brief I2C defaults for the ESP32-S2 / ESP32-S3 Arduino example.
 *
 * Adjust these values for your board. The application supplies the pins to
 * Wire and its bus-reset callback. The driver owns no pins.
 */

#pragma once

#include <stdint.h>

#include "examples/common/I2cTransport.h"

namespace board {

/// @brief I2C SDA pin (data line). Example default for ESP32-S2/S3.
static constexpr int I2C_SDA = 8;

/// @brief I2C SCL pin (clock line). Example default for ESP32-S2/S3.
static constexpr int I2C_SCL = 9;

/// @brief I2C clock frequency in Hz.
static constexpr uint32_t I2C_FREQ_HZ = 400000;

/// @brief I2C timeout in milliseconds for example transactions.
static constexpr uint16_t I2C_TIMEOUT_MS = 50;

/// @brief Initialize I2C for examples using the default config.
inline bool initI2c() {
  return transport::initWire(I2C_SDA, I2C_SCL, I2C_FREQ_HZ, I2C_TIMEOUT_MS);
}

}  // namespace board
