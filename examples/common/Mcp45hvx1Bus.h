// The I2C callbacks of the driver on the shared bus of testkit/, for Arduino and ESP-IDF.
#pragma once

#include <MCP45HVX1/Config.h>

#include "testkit/testkit_i2c.h"

namespace mcp45hvx1_bus {

inline MCP45HVX1::Status answer(const testkit::I2cResult& r) {
  using MCP45HVX1::Err;
  using MCP45HVX1::Status;
  if (r.ok()) return Status::Ok();
  if (r.cause == testkit::I2cCause::Timeout) return Status::Error(Err::I2C_TIMEOUT, "I2C timeout", r.raw);  // also a lock that was not free
  if (!r.sent) return Status::Error(Err::INVALID_PARAM, "Refused before the bus was used", r.raw);
  if (r.cause == testkit::I2cCause::Nack) return Status::Error(Err::I2C_NACK_ADDR, "Nobody answers at this address", r.raw);  // only from probe()
  return Status::Error(Err::I2C_ERROR, r.maybeNack ? "I2C error, maybe no acknowledge" : "I2C error", r.raw);
}
inline MCP45HVX1::Status answer(const testkit::I2cReset& r) {
  using testkit::I2cLines;
  if (r.ok()) return MCP45HVX1::Status::Ok();
  return MCP45HVX1::Status::Error(MCP45HVX1::Err::I2C_BUS,
                                  r.lines == I2cLines::SdaLow   ? "SDA stays low"
                                  : r.lines == I2cLines::SclLow ? "SCL stays low"
                                                                : "The I2C driver did not start",
                                  r.driver);
}
inline MCP45HVX1::Status write(uint8_t address, const uint8_t* data, size_t size, uint32_t limitMs, void* user) {
  return answer(static_cast<testkit::I2cBus*>(user)->write(address, data, size, limitMs));
}
inline MCP45HVX1::Status writeRead(uint8_t address, const uint8_t* tx, size_t txSize, uint8_t* rx, size_t rxSize, uint32_t limitMs, void* user) {
  return answer(static_cast<testkit::I2cBus*>(user)->transfer(address, tx, txSize, rx, rxSize, limitMs));
}
/// Start, nine ones, Start, Stop (8.2). The Start comes before the clocks, so the chip does not take the ones as the rest of a
/// write that was cut off.
inline MCP45HVX1::Status reset(void* user) { return answer(static_cast<testkit::I2cBus*>(user)->reset(true)); }

/// The bus must live as long as the driver uses it.
inline void connect(MCP45HVX1::Config& config, testkit::I2cBus& bus) {
  config.i2cWrite = write;
  config.i2cWriteRead = writeRead;
  config.i2cUser = &bus;
  config.busReset = reset;
  config.controlUser = &bus;
}

}  // namespace mcp45hvx1_bus
