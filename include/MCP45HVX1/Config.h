/// @file Config.h
/// @brief Transport callbacks and runtime configuration for MCP45HVX1.
#pragma once

#include <cstddef>
#include <cstdint>

#include "MCP45HVX1/Status.h"

namespace MCP45HVX1 {

/// I2C write callback signature.
///
/// Must support up to cmd::MAX_COMMAND_CHUNK (64) bytes in one transaction.
/// Reject unsupported lengths before bus I/O with INVALID_PARAM; failures
/// after bytes may have reached the chip must retain their transport error.
///
/// @param addr 7-bit I2C address.
/// @param data Bytes to write. May be null only when len is zero.
/// @param len Number of bytes to write.
/// @param timeoutMs Transaction timeout in milliseconds.
/// @param user User context from Config::i2cUser.
/// @return Status::Ok() when the transfer is ACKed.
using I2cWriteFn = Status (*)(uint8_t addr, const uint8_t* data, size_t len,
                              uint32_t timeoutMs, void* user);

/// I2C write-then-read callback signature.
///
/// txData may be null only when txLen is zero. A zero-length TX phase is used for
/// the MCP45HVX1 documented "last address" read format.
/// Reserve INVALID_CONFIG, INVALID_PARAM, NOT_INITIALIZED, UNSUPPORTED and BUSY
/// for rejection before bus access. If the command may have reached the device,
/// return the transport error, or I2C_ERROR if the cause is unknown.
///
/// @param addr 7-bit I2C address.
/// @param txData Optional write phase bytes.
/// @param txLen Number of write phase bytes.
/// @param rxData Receive buffer. May be null only when rxLen is zero.
/// @param rxLen Number of bytes to read.
/// @param timeoutMs Transaction timeout in milliseconds.
/// @param user User context from Config::i2cUser.
/// @return Status::Ok() when the combined transfer succeeds.
using I2cWriteReadFn = Status (*)(uint8_t addr, const uint8_t* txData, size_t txLen,
                                  uint8_t* rxData, size_t rxLen, uint32_t timeoutMs,
                                  void* user);

/// Optional bus reset callback.
///
/// Use this for the datasheet software reset sequence (Start, nine '1' bits,
/// Start, Stop). The first Start must come before the clocks: clocks with SDA
/// high complete a cut-off write with ones and can move the wiper. The core
/// driver cannot drive SCL/SDA because it is intentionally board-agnostic.
///
/// @param user User context from Config::controlUser.
/// @return Status::Ok() when the bus-reset sequence completes.
using BusResetFn = Status (*)(void* user);

/// Millisecond timestamp callback.
///
/// @param user User context from Config::timeUser.
/// @return Monotonic milliseconds used for health timestamps.
using NowMsFn = uint32_t (*)(void* user);

/// MCP45HVX1 wiper resolution variant.
enum class Resolution : uint8_t {
  Bits7 = 7,  ///< MCP45HV31, valid wiper codes 0x00-0x7F
  Bits8 = 8   ///< MCP45HV51, valid wiper codes 0x00-0xFF
};

/// Nominal RAB resistance option from the device ordering code.
enum class ResistanceOption : uint8_t {
  R5K,    ///< -502, nominal 5 kOhm
  R10K,   ///< -103, nominal 10 kOhm
  R50K,   ///< -503, nominal 50 kOhm
  R100K   ///< -104, nominal 100 kOhm
};

/// Configuration for an MCP45HVX1 driver instance.
///
/// The core driver never accesses Arduino Wire directly. All bus operations go
/// through the callbacks stored here so the same driver can be used from tests,
/// Arduino examples, or another RTOS transport. Callback pointers and all user
/// contexts are non-owning and must outlive the driver instance or every
/// operation using this configuration. The core does not lock around callbacks;
/// applications must serialize shared bus/driver access externally. Callbacks
/// are expected to run from normal task/thread context, not an ISR.
struct Config {
  // === I2C Transport (required) ===
  I2cWriteFn i2cWrite = nullptr;         ///< I2C write function pointer
  I2cWriteReadFn i2cWriteRead = nullptr; ///< I2C write-read/read function pointer
  void* i2cUser = nullptr;               ///< User context for callbacks
  BusResetFn busReset = nullptr;         ///< Optional I2C bus reset/software-reset callback
  void* controlUser = nullptr;           ///< User context for busReset

  // === Timing Hooks (optional) ===
  NowMsFn nowMs = nullptr;               ///< Optional monotonic millisecond source for health timestamps
  void* timeUser = nullptr;              ///< User context for timing hook

  // === Device Settings ===
  uint8_t i2cAddress = 0x3C;             ///< 0x3C-0x3F per DS20005304B Table 6-2
  uint32_t i2cTimeoutMs = 50;            ///< I2C transaction timeout in ms
  Resolution resolution = Resolution::Bits8; ///< Device variant, MCP45HV51 by default
  ResistanceOption resistance = ResistanceOption::R10K; ///< Nominal RAB option for helper math
  bool allowGeneralCall = false;       ///< Explicit opt-in for unsafe broadcast General Call helpers

  // === Optional Initialization Writes ===
  bool writeInitialWiper = false;        ///< Output-changing Wiper write during begin() when true
  uint8_t initialWiperCode = 0x7F;       ///< Wiper code for explicit startup write
  bool writeInitialTcon = false;         ///< Output-changing TCON write during begin() when true
  uint8_t initialTcon = 0xFF;            ///< TCON value for explicit startup write

  // === Startup Checks ===
  bool requirePowerOnDefaults = false;   ///< Require readback to equal POR/BOR defaults during begin()
  bool requireReadMsbZero = true;        ///< Require readback MSB byte to be 0x00

  // === Health Tracking ===
  uint8_t offlineThreshold = 5;          ///< Failures in a row before the OFFLINE label, 0 counts as 1
};

}  // namespace MCP45HVX1
