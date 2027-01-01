/// @file Status.h
/// @brief Error codes and status values returned by MCP45HVX1 operations.
#pragma once

#include <cstdint>

namespace MCP45HVX1 {

/// Error codes for all MCP45HVX1 operations.
/// Append new codes to preserve the numeric values of existing codes.
enum class Err : uint8_t {
  OK = 0,                    ///< Operation successful
  NOT_INITIALIZED,           ///< begin() not called
  INVALID_CONFIG,            ///< Invalid configuration parameter
  I2C_ERROR,                 ///< I2C communication failure
  TIMEOUT,                   ///< Operation timed out
  INVALID_PARAM,             ///< Invalid parameter value
  DEVICE_NOT_FOUND,          ///< Device not responding on I2C bus
  REGISTER_MISMATCH,         ///< Register value does not match expected device behavior
  BUSY,                      ///< A poll job is active; finish it before starting another operation
  IN_PROGRESS,               ///< Poll-chunked operation remains active; call pollJob() again
  UNSUPPORTED,               ///< Operation is not supported by documented registers

  // I2C transport details
  I2C_NACK_ADDR,             ///< I2C address not acknowledged
  I2C_NACK_DATA,             ///< I2C data byte not acknowledged
  I2C_TIMEOUT,               ///< I2C transaction timeout
  I2C_BUS,                   ///< I2C bus error (arbitration lost, etc.)

  OFFLINE,                   ///< No call returns this any more, see DriverState::OFFLINE
  STATE_UNKNOWN              ///< Wiper step refused: the wiper is unproven, read or write it first
};

/// Status structure returned by all fallible operations.
struct Status {
  Err code = Err::OK;        ///< Error code (OK on success)
  int32_t detail = 0;        ///< Implementation-specific detail
  const char* msg = "";      ///< Static string describing the error

  /// Default constructor (OK status).
  constexpr Status() = default;

  /// Construct with explicit fields.
  /// @param c Error code.
  /// @param d Implementation-specific detail value.
  /// @param m Static message string. The driver never takes ownership.
  constexpr Status(Err c, int32_t d, const char* m) : code(c), detail(d), msg(m) {}

  /// @return true if operation succeeded.
  constexpr bool ok() const { return code == Err::OK; }

  /// @return true if operation is in progress.
  constexpr bool inProgress() const { return code == Err::IN_PROGRESS; }

  /// Create a success status.
  /// @return Status with Err::OK and a static "OK" message.
  static constexpr Status Ok() { return Status{Err::OK, 0, "OK"}; }

  /// Create an in-progress status.
  /// @param message Static message string.
  /// @return Status with Err::IN_PROGRESS and the provided message.
  static constexpr Status InProgress(const char* message = "Operation in progress") {
    return Status{Err::IN_PROGRESS, 0, message};
  }

  /// Create an error status.
  /// @param err Error code.
  /// @param message Static error message string.
  /// @param detailCode Optional implementation-specific detail.
  /// @return Status with the provided error fields.
  static constexpr Status Error(Err err, const char* message, int32_t detailCode = 0) {
    return Status{err, detailCode, message};
  }
};

}  // namespace MCP45HVX1
