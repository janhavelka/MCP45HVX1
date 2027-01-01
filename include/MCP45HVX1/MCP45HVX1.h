/// @file MCP45HVX1.h
/// @brief Public API for the MCP45HVX1 high-voltage I2C digital potentiometer.
#pragma once

#include <cstddef>
#include <cstdint>

#include "MCP45HVX1/CommandTable.h"
#include "MCP45HVX1/Config.h"
#include "MCP45HVX1/Status.h"
#include "MCP45HVX1/Version.h"

namespace MCP45HVX1 {

/// Driver state for health monitoring. It is a label: no call is refused because
/// of it. The next good read or write of a register sets READY. recover() and its
/// job need both registers for that. probe(), resetI2cState() and the General Call
/// helpers never set READY.
enum class DriverState : uint8_t {
  UNINIT,    ///< begin() not called or end() called
  READY,     ///< Operational, consecutiveFailures == 0
  DEGRADED,  ///< 1 <= consecutiveFailures < offlineThreshold, or zero after
             ///< Wiper succeeds in an incomplete recovery from DEGRADED.
  OFFLINE    ///< consecutiveFailures >= offlineThreshold
};

/// Terminal selector for TCON helpers.
enum class Terminal : uint8_t {
  A,  ///< P0A terminal
  W,  ///< P0W wiper terminal
  B   ///< P0B terminal
};

/// Common terminal connection presets.
enum class TerminalMode : uint8_t {
  Potentiometer, ///< A, W, and B connected
  RheostatBToW,  ///< P0A disconnected; P0B and P0W connected
  RheostatAToW,  ///< P0B disconnected; P0A and P0W connected
  WiperFloating, ///< P0W disconnected; P0A and P0B connected
  Shutdown,      ///< TCON software shutdown via R0HW=0, not the external SHDN pin.
  Custom         ///< Valid TCON state that does not match a named preset
};

/// Snapshot of current device registers.
struct RegisterSnapshot {
  uint8_t wiper = 0; ///< Volatile Wiper 0 register
  uint8_t tcon = 0;  ///< Volatile TCON0 register
};

/// One command of MCP45HVX1::sendCommands().
struct RegisterCommand {
  cmd::Command command = cmd::Command::WriteData; ///< WriteData, Increment or Decrement.
  uint8_t reg = cmd::REG_WIPER0; ///< REG_WIPER0 or REG_TCON0. Steps exist only for the wiper.
  uint8_t value = 0;             ///< Register value, only for WriteData.
};

/// Active or most recently completed poll-job type.
enum class JobType : uint8_t {
  None,            ///< No job has been started.
  SetWiper,        ///< One-instruction raw Wiper write.
  ReadSnapshot,    ///< Chunked Wiper then TCON readback.
  SetTerminal,     ///< Chunked TCON read-modify-write terminal helper.
  IncrementWiper,  ///< Chunked Wiper increment command sequence.
  DecrementWiper,  ///< Chunked Wiper decrement command sequence.
  Recover          ///< Chunked Wiper/TCON recovery readback.
};

/// Snapshot of the active or most recently completed poll job.
struct JobSnapshot {
  JobType type = JobType::None; ///< Current or last job type.
  bool active = false;          ///< true while pollJob() still has work to do.
  bool outputChanging = false;  ///< true when the job can change Wiper/TCON state.
  uint8_t instructionsCompleted = 0; ///< Successfully acknowledged instructions.
  uint8_t instructionsPlanned = 0;   ///< Planned register-read or command-write instructions.
  uint8_t lastPollInstructions = 0;  ///< I2C instructions attempted by the last pollJob().
  Status status = Status::Ok();      ///< Last job status.
  RegisterSnapshot registers;        ///< Completed readback result for snapshot/recover jobs.
  bool registersValid = false;       ///< true when registers contains a completed readback.
};

/// Decoded terminal-control register fields.
struct TerminalStatus {
  bool softwareShutdown = false; ///< true when TCON R0HW=0; does not report SHDN pin
  bool terminalA = false;        ///< Decoded TCON P0A connection bit; SHDN can override
  bool terminalW = false;        ///< Decoded TCON P0W connection bit; SHDN can override
  bool terminalB = false;        ///< Decoded TCON P0B connection bit; SHDN can override
  TerminalMode mode = TerminalMode::Potentiometer; ///< Best-fit decoded mode
};

/// Static device/configuration information derived from Config.
struct DeviceInfo {
  uint8_t i2cAddress = cmd::DEFAULT_ADDRESS; ///< Active 7-bit I2C address.
  Resolution resolution = Resolution::Bits8; ///< Configured wiper-code resolution.
  ResistanceOption resistance = ResistanceOption::R10K; ///< Nominal RAB option.
  uint8_t maxWiperCode = cmd::WIPER_MAX_8BIT; ///< Largest valid volatile wiper code.
  uint8_t defaultWiperCode = cmd::WIPER_DEFAULT_8BIT; ///< POR/BOR wiper code.
  uint32_t nominalResistanceOhms = 10000; ///< Nominal A-to-B resistance in ohms.
  float nominalStepOhms = 0.0f; ///< Ideal code-to-code resistance step in ohms.
  float maxTerminalCurrentMilliAmps = 12.5f; ///< Datasheet terminal-current limit.
};

/// Static summary of the published silicon errata that affects bus planning.
/// This is release-gate input for documentation/CLI diagnostics, not proof that
/// a specific board or silicon lot is safe for shared-bus or General Call use.
struct SiliconErrataInfo {
  const char* documentNumber = "DS80000649B"; ///< Microchip errata document number.
  const char* documentRevision = "B (July 2015)"; ///< Errata revision used by this driver.
  const char* documentTitle = "MCP45HVX1 Rev. A1 Silicon/Data Sheet Errata"; ///< Source title.
  const char* markingSummary =
      "Rev A1 through 1518NNN; Rev A2/current sample starts 1520NNN"; ///< Marking guide.
  bool sharedBusI2cHazard = true; ///< Device may accept traffic addressed to another client.
  bool generalCallAddressDecodeHazard = true; ///< Invalid GC command address bits can alias.
  bool hardwareGeneralCallBitIgnored = true; ///< Hardware GC bit is not decoded as specified.
  bool uniqueBusWorkaroundForAffectedSilicon = true; ///< Errata workaround uses an isolated bus.
  bool productionReleaseGateRequired = true; ///< Production release must review silicon errata.
  bool sharedBusRiskAcceptanceRequired = true; ///< Shared-bus use needs isolated-bus proof or risk acceptance.
  bool generalCallRequiresIsolatedBusEvidence = true; ///< Output-changing GC requires isolated-bus evidence.
};

/// Snapshot of the current driver settings and health state.
struct SettingsSnapshot {
  Config config;                 ///< Active runtime configuration snapshot
  DriverState state = DriverState::UNINIT; ///< Current lifecycle/health state.
  bool initialized = false;      ///< True after baseline initialization succeeds.
  uint32_t lastOkMs = 0;         ///< Timestamp of the last tracked successful device transfer.
  uint32_t lastErrorMs = 0;      ///< Timestamp of the last counted failure.
  Status lastError = Status::Ok(); ///< Most recent counted failure, retained after success.
  bool hardwareStateUncertain = false; ///< true while a register is unproven
  Status hardwareStateUncertainError = Status::Ok(); ///< Reason for it, OK when both are proven
  uint8_t consecutiveFailures = 0; ///< Saturating consecutive failure count.
  uint32_t totalFailures = 0;    ///< Saturating counted failures since begin()/end().
  uint32_t totalSuccess = 0;     ///< Saturating tracked device successes since begin()/end().
  bool cachedWiperKnown = false; ///< True when cachedWiper is valid.
  uint8_t cachedWiper = 0;      ///< Last read, written or predicted code. History, not a new reading.
  bool cachedTconKnown = false;  ///< True when cachedTcon is valid.
  uint8_t cachedTcon = 0;       ///< Last read or written value. History, not a new reading.
  bool addressPointerKnown = false; ///< True when the last-address register is known.
  uint8_t addressPointer = cmd::REG_WIPER0; ///< Last-address register when known.
};

/// MCP45HVX1 driver class.
///
/// The driver is stateful: it stores non-owning callback pointers, user
/// contexts, health counters, and volatile register cache state. Callback
/// targets and user contexts must outlive every call that can use them. Public
/// APIs are synchronous, not internally serialized, and not ISR-safe.
/// The core does not own analog rails or hardware pins. SHDN is an external
/// active-low pin and WLAT is an external wiper-latch pin unless an application
/// adapter explicitly controls them.
///
/// Last known values. The cached values are history. If the chip alone
/// restarts, its wiper is at half scale and TCON is FFh with all terminals
/// connected, and no flag reports it. One read that differs from the last known
/// value is taken as the sign: hardwareStateUncertain() is true until the other
/// register is read or written too. A read that agrees proves only its own
/// register. An application that learns of a restart in another way calls
/// invalidateDeviceState().
///
/// Failed writes. A write that failed after it may have reached the chip has an
/// unknown effect. The driver marks the register and never repeats the write.
/// Wiper steps then return STATE_UNKNOWN, because their result depends on the
/// old code, and sendCommands() does so for a step before its first wiper write.
/// Reads, complete writes, recover() and General Call stay open.
///
/// Time. A direct call takes at most its number of transfers times
/// Config::i2cTimeoutMs, plus the time by which the transport can pass its
/// limit. That is one transfer, except: begin() four, recover(), readSnapshot(),
/// setTerminalEnabled(), setSoftwareShutdown() and restorePowerOnDefaults() two,
/// wiper steps one for every 64 steps.
///
/// Calls that write to the chip. Both registers are volatile: there is no wear,
/// no write limit and no permanent function. Each write changes the analog output
/// at once, if the WLAT and SHDN pins allow it, and can be undone by writing the
/// old value. Every other public call writes nothing.
///
/// | Call | Writes | Undo |
/// | --- | --- | --- |
/// | begin() | Nothing by default, with writeInitialWiper or writeInitialTcon these values | Write the old values |
/// | writeWiper(), writeWiperFraction(), startSetWiperJob() | Wiper | writeWiper() with the old code |
/// | incrementWiper(), decrementWiper(), startIncrementWiperJob(), startDecrementWiperJob() | Wiper, up to 255 steps | writeWiper() with the old code, opposite steps are wrong after an end stop |
/// | writeTcon(), setTerminalEnabled(), setSoftwareShutdown(), setTerminalMode(), startSetTerminalJob() | TCON | writeTcon() with the old value |
/// | writeRegister() | The given register | The same call with the old value |
/// | sendCommands() | The given registers and steps, one after the other | Write the old values |
/// | restorePowerOnDefaults(), resetToDefaults() | Wiper to half scale, then TCON FFh: all terminals connected | Write the old values |
/// | pollJob() | The writes of the active job | See the start call |
/// | generalCallWriteWiper(), generalCallWriteTcon(), generalCallIncrementWiper(), generalCallDecrementWiper() | The register of every device on the bus that takes the General Call | The driver of each device writes its old value |
class MCP45HVX1 {
public:
  MCP45HVX1() = default;
  MCP45HVX1(const MCP45HVX1&) = delete;
  MCP45HVX1& operator=(const MCP45HVX1&) = delete;
  MCP45HVX1(MCP45HVX1&&) = delete;
  MCP45HVX1& operator=(MCP45HVX1&&) = delete;

  // =========================================================================
  // Lifecycle
  // =========================================================================

  /// Initialize the driver with configuration.
  ///
  /// The chip has no identity register. OK means that a device at this address
  /// gave two answers in the format of this chip.
  /// The configuration is copied before the driver resets its state. Passing
  /// getConfig() from this instance reapplies the same startup policy.
  /// By default this only reads Wiper/TCON to verify presence and cache state.
  /// It does not delay for POR/BOR; applications must ensure rails, reset, SHDN,
  /// and WLAT are stable before calling begin().
  /// Output-changing startup writes are opt-in via Config::writeInitialWiper
  /// and Config::writeInitialTcon and run only after baseline reads succeed.
  /// With both writes enabled, shutdown or disconnect-only TCON changes run
  /// first. Leaving shutdown or connecting any previously open terminal runs
  /// after the wiper write. This ordering does not prove physical output state.
  /// If an optional startup write fails, the driver preserves config/transport
  /// state for readback/recover diagnostics and uses hardwareStateUncertain()
  /// for ambiguous write failures.
  /// Baseline address NACK maps to DEVICE_NOT_FOUND; timeout, bus, data-NACK,
  /// generic I2C, and register-format failures are returned as reported.
  ///
  /// @param config Transport callbacks, device address, variant, and startup policy.
  /// @return Status::Ok() when the baseline cache is valid and optional writes, if any, succeeded.
  Status begin(const Config& config);

  /// Legacy compatibility hook. This function performs no work.
  /// Use pollJob() to advance poll-chunked operations.
  /// @param nowMs Current monotonic time in milliseconds.
  [[deprecated("tick() is a no-op; use pollJob() for poll-chunked jobs")]]
  void tick(uint32_t nowMs);

  /// Shutdown the driver object. Sends nothing, wiper and terminals stay as they are.
  void end();

  // =========================================================================
  // Poll-Chunked Jobs
  // =========================================================================

  /// Start a one-instruction raw Wiper write job.
  /// pollJob() executes at most one instruction for this output-changing job.
  /// @param code New raw wiper code.
  /// @return Status::Ok() when the job is accepted.
  Status startSetWiperJob(uint8_t code);

  /// Start a chunked readback of Wiper then TCON.
  /// @return Status::Ok() when the job is accepted.
  Status startReadSnapshotJob();

  /// Start a chunked terminal read-modify-write helper.
  /// @param terminal Terminal selector.
  /// @param enabled true to connect the terminal switch, false to open it.
  /// @return Status::Ok() when the job is accepted.
  Status startSetTerminalJob(Terminal terminal, bool enabled);

  /// Start a chunked Wiper increment sequence.
  /// @param steps Number of increment commands to send; zero is a no-op.
  /// @return As incrementWiper(), or Status::Ok() when the job is accepted.
  Status startIncrementWiperJob(uint8_t steps = 1);

  /// Start a chunked Wiper decrement sequence.
  /// @param steps Number of decrement commands to send; zero is a no-op.
  /// @return As decrementWiper(), or Status::Ok() when the job is accepted.
  Status startDecrementWiperJob(uint8_t steps = 1);

  /// Start a chunked recovery readback job, see recover(). The starting state
  /// holds between the two reads.
  /// @return Status::Ok() when the job is accepted.
  Status startRecoverJob();

  /// Execute up to maxInstructions I2C instructions from the active job.
  ///
  /// A register read or a command write chunk is one instruction. Direct
  /// output-changing Wiper and Wiper step jobs execute at most one instruction
  /// per poll even when maxInstructions is larger.
  /// Polling a finished job sets lastPollInstructions to zero without bus
  /// traffic. The rest of the snapshot stays unchanged.
  /// @param nowMs Current monotonic time in milliseconds; reserved for caller scheduling.
  /// @param maxInstructions Maximum instructions to attempt in this poll.
  /// @return IN_PROGRESS while work remains, otherwise the final job status;
  /// INVALID_PARAM if no job has been started since construction/begin()/end().
  Status pollJob(uint32_t nowMs, uint8_t maxInstructions);

  /// @return Active or most recently completed job snapshot.
  JobSnapshot getJobSnapshot() const { return _job.snapshot; }

  /// Copy active or most recently completed job snapshot.
  /// @param out Receives the job snapshot.
  /// @return Status::Ok().
  Status getJobSnapshot(JobSnapshot& out) const;

  /// @return true while a poll job is active.
  bool jobActive() const { return _job.snapshot.active; }

  // =========================================================================
  // Diagnostics
  // =========================================================================

  /// Check if device is present on the bus without changing health counters or
  /// driver state. The raw read may update address-pointer knowledge. It proves
  /// no register. A wiper that differs from its last known value, or an answer
  /// that is not valid, sets hardwareStateUncertain() for both registers.
  /// Address NACK maps to DEVICE_NOT_FOUND; timeout, bus, data-NACK, generic I2C,
  /// and register-format errors are returned as reported.
  /// @return Status::Ok() on ACK/read success, otherwise transport or presence error.
  Status probe();

  /// Read Wiper and then TCON, and so prove that the chip answers and what it holds.
  /// Writes nothing: after a restart of the chip its wiper stays at half scale
  /// and the terminals stay connected until the application writes them. Does
  /// not run the bus-reset callback. Each good read proves its register. From
  /// DEGRADED or OFFLINE the state changes to READY only after both reads. From
  /// DEGRADED the Wiper read clears consecutiveFailures, and the state holds even
  /// if the TCON callback rejects the request locally.
  /// If only TCON differs from its last known value, the chip can have restarted
  /// between the two reads: the wiper then stays unproven, call recover() again.
  /// @return Status::Ok() when both registers were read.
  Status recover();

  /// Tell the driver that the chip may have restarted, for example after its
  /// supply failed or after another driver sent a General Call. Sends nothing.
  /// Wiper, TCON and the address pointer become unknown, see
  /// hardwareStateUncertain(), until each register is read or written again.
  /// @return Status::Ok(), or BUSY while a poll job is active.
  Status invalidateDeviceState();

  /// Run the optional board-provided I2C bus/software-reset callback.
  /// This resets only the I2C interface state, not Wiper/TCON registers. A write
  /// that was cut off before stays unproven.
  /// A successful callback does not prove device presence, update register cache,
  /// clear hardware uncertainty, or mark an OFFLINE/DEGRADED driver READY.
  /// @return Status::Ok() when the callback succeeds, or UNSUPPORTED if none was provided.
  Status resetI2cState();

  /// Write the documented POR/BOR values, Wiper first and then TCON FFh, which
  /// connects all terminals. If the wiper write fails, TCON is not written.
  /// @return Status::Ok() after both writes, else the error of the failed one.
  Status restorePowerOnDefaults();

  /// Backward-friendly alias for restorePowerOnDefaults().
  /// @return Result from restorePowerOnDefaults().
  Status resetToDefaults() { return restorePowerOnDefaults(); }

  // =========================================================================
  // Driver State
  // =========================================================================

  /// @return Current driver health state.
  DriverState state() const { return _driverState; }

  /// @return Current driver health state; compatibility alias for sibling drivers.
  DriverState driverState() const { return state(); }

  /// @return true after begin() establishes config/transport state and before end().
  /// A failed optional startup write can still leave this true for diagnostics.
  bool isInitialized() const { return _initialized; }

  /// @return true when the driver is READY or DEGRADED.
  bool isOnline() const {
    return _driverState == DriverState::READY || _driverState == DriverState::DEGRADED;
  }

  /// @return Reference to the driver's configuration, valid for its lifetime.
  /// begin() and end() replace its contents. Copy by value to retain a snapshot.
  /// Callback contexts remain non-owning.
  const Config& getConfig() const { return _config; }

  /// @return Copy of current settings, health counters, and register-cache state.
  SettingsSnapshot getSettings() const;

  /// Copy current settings, health counters, and register-cache state.
  /// @param out Receives the settings snapshot.
  /// @return Status::Ok(); this form matches the sibling driver snapshot API.
  Status getSettings(SettingsSnapshot& out) const;

  /// @return Static helper information for the configured variant.
  DeviceInfo getDeviceInfo() const;

  /// Published silicon errata summary for board-level and CLI diagnostics.
  /// @return Static errata summary derived from DS80000649B.
  static constexpr SiliconErrataInfo siliconErrataInfo() { return SiliconErrataInfo{}; }

  // =========================================================================
  // Health Tracking
  // =========================================================================

  /// @return Timestamp of the last tracked successful bus operation.
  uint32_t lastOkMs() const { return _lastOkMs; }

  /// @return Timestamp of the last tracked failure.
  uint32_t lastErrorMs() const { return _lastErrorMs; }

  /// @return Last tracked error status.
  Status lastError() const { return _lastError; }

  /// @return true while Wiper or TCON is unproven: a failed write, a read that
  /// differed from the last known value, or invalidateDeviceState(). A good read
  /// or a complete write proves its register again.
  bool hardwareStateUncertain() const { return _trust.wiperUnproven || _trust.tconUnproven; }

  /// @return Reason for hardwareStateUncertain(), OK when both registers are proven.
  Status hardwareStateUncertainError() const { return _trust.error; }

  /// @return Current consecutive tracked failure count.
  uint8_t consecutiveFailures() const { return _consecutiveFailures; }

  /// @return Total tracked failures since the last lifecycle reset or begin attempt.
  uint32_t totalFailures() const { return _totalFailures; }

  /// @return Total tracked successes since the last lifecycle reset or begin attempt.
  uint32_t totalSuccess() const { return _totalSuccess; }

  // =========================================================================
  // Wiper API
  // =========================================================================

  /// Read volatile Wiper 0.
  /// @param code Receives the raw wiper code.
  /// @return Status::Ok() on a valid readback.
  Status readWiper(uint8_t& code);

  /// Write volatile Wiper 0. Rejects codes outside the configured resolution.
  /// @param code New raw wiper code.
  /// @return Status::Ok() after the write is ACKed and cached. Ambiguous transport failures
  /// mark the Wiper cache unknown and set hardwareStateUncertain().
  Status writeWiper(uint8_t code);

  /// Increment volatile Wiper 0 by one or more steps.
  /// After a failure none, some or all steps are done. They are never repeated.
  /// @param steps Number of increment commands to send; zero is a no-op.
  /// @return Status::Ok() when all steps were acknowledged, STATE_UNKNOWN without
  /// traffic while the wiper is unproven.
  Status incrementWiper(uint8_t steps = 1);

  /// Decrement volatile Wiper 0 by one or more steps.
  /// After a failure none, some or all steps are done. They are never repeated.
  /// @param steps Number of decrement commands to send; zero is a no-op.
  /// @return Status::Ok() when all steps were acknowledged, STATE_UNKNOWN without
  /// traffic while the wiper is unproven.
  Status decrementWiper(uint8_t steps = 1);

  /// Convert a normalized 0.0-1.0 position to the nearest valid wiper code.
  /// A value within float rounding of the middle between two codes can give
  /// either of them.
  /// @param fraction Normalized target position; values outside range are clamped.
  /// @param resolution Device resolution variant.
  /// @return Nearest valid raw wiper code.
  static uint8_t codeFromFraction(float fraction, Resolution resolution);

  /// Convert a wiper code to normalized 0.0-1.0 position.
  /// @param code Raw wiper code.
  /// @param resolution Device resolution variant.
  /// @return Normalized position in the range 0.0 to 1.0 after code clamping.
  static float fractionFromCode(uint8_t code, Resolution resolution);

  /// Read volatile Wiper 0 as a normalized 0.0-1.0 position.
  /// @param fraction Receives the normalized position.
  /// @return Status::Ok() on a valid wiper read.
  Status readWiperFraction(float& fraction);

  /// Write volatile Wiper 0 from a normalized 0.0-1.0 position.
  /// Unlike codeFromFraction(), this output-changing API rejects values outside
  /// 0.0-1.0 instead of clamping them.
  /// @param fraction Normalized target position in the inclusive range 0.0-1.0.
  /// @return Status::Ok() after the resulting code is written, or INVALID_PARAM for out of range.
  Status writeWiperFraction(float fraction);

  /// Maximum valid wiper code for a resolution.
  /// @param resolution Device resolution variant.
  /// @return 0x7F for 7-bit devices, 0xFF for 8-bit devices.
  static constexpr uint8_t maxWiperCode(Resolution resolution) {
    return resolution == Resolution::Bits7 ? cmd::WIPER_MAX_7BIT : cmd::WIPER_MAX_8BIT;
  }

  /// POR/BOR default wiper code for a resolution.
  /// @param resolution Device resolution variant.
  /// @return Documented volatile Wiper 0 reset code.
  static constexpr uint8_t defaultWiperCode(Resolution resolution) {
    return resolution == Resolution::Bits7 ? cmd::WIPER_DEFAULT_7BIT : cmd::WIPER_DEFAULT_8BIT;
  }

  /// Nominal end-to-end resistance in ohms for an ordering option.
  /// @param option Resistance ordering code.
  /// @return Nominal A-to-B resistance in ohms.
  static constexpr uint32_t nominalResistanceOhms(ResistanceOption option) {
    return option == ResistanceOption::R5K
               ? 5000
               : (option == ResistanceOption::R10K
                      ? 10000
                      : (option == ResistanceOption::R50K ? 50000 : 100000));
  }

  /// Ideal step resistance in ohms. Excludes tolerance, wiper resistance, INL/DNL, and leakage.
  /// @param option Resistance ordering code.
  /// @param resolution Device resolution variant.
  /// @return Ideal end-to-end resistance divided by the maximum code.
  static float stepResistanceOhms(ResistanceOption option, Resolution resolution);

  /// Datasheet maximum terminal current in mA for a nominal RAB option.
  /// @param option Resistance ordering code.
  /// @return Terminal-current limit in milliamps.
  static constexpr float maxTerminalCurrentMilliAmps(ResistanceOption option) {
    return option == ResistanceOption::R5K
               ? 25.0f
               : (option == ResistanceOption::R10K ? 12.5f : 6.5f);
  }

  /// Ideal B-to-W resistance in ohms for a wiper code.
  /// @param code Raw wiper code.
  /// @param option Resistance ordering code.
  /// @param resolution Device resolution variant.
  /// @return Ideal B-to-W resistance in ohms.
  static float resistanceBToWOhms(uint8_t code, ResistanceOption option, Resolution resolution);

  /// Ideal A-to-W resistance in ohms for a wiper code.
  /// @param code Raw wiper code.
  /// @param option Resistance ordering code.
  /// @param resolution Device resolution variant.
  /// @return Ideal A-to-W resistance in ohms.
  static float resistanceAToWOhms(uint8_t code, ResistanceOption option, Resolution resolution);

  // =========================================================================
  // Terminal Control API
  // =========================================================================

  /// Read volatile TCON0.
  /// @param value Receives the raw TCON0 byte.
  /// @return Status::Ok() on a valid readback.
  Status readTcon(uint8_t& value);

  /// Write volatile TCON0. Reserved upper bits are forced to 1.
  /// This changes TCON software terminal state only. The external SHDN pin can
  /// override the physical terminal output without changing the register.
  /// @param value Requested TCON0 byte; reserved bits are sanitized before write.
  /// @return Status::Ok() after the sanitized value is written and cached. Ambiguous transport
  /// failures mark the TCON cache unknown and set hardwareStateUncertain().
  Status writeTcon(uint8_t value);

  /// Configure one terminal's connection bit.
  /// @param terminal Terminal selector.
  /// @param enabled true to connect the terminal switch, false to open it.
  /// @return Status::Ok() after TCON0 is updated.
  Status setTerminalEnabled(Terminal terminal, bool enabled);

  /// Read one terminal's connection bit from TCON0.
  /// @param terminal Terminal selector.
  /// @param enabled Receives the decoded terminal switch state.
  /// @return Status::Ok() on a valid TCON0 read.
  Status getTerminalEnabled(Terminal terminal, bool& enabled);

  /// Enable or disable TCON software shutdown via R0HW.
  /// This is not control of the external active-low SHDN hardware pin.
  /// @param enabled true to enter TCON software shutdown, false to keep R0HW connected.
  /// @return Status::Ok() after TCON0 is updated.
  Status setSoftwareShutdown(bool enabled);

  /// Read TCON software shutdown bit state from TCON0.
  /// This does not report the physical SHDN pin level.
  /// @param enabled Receives true when TCON software shutdown is active.
  /// @return Status::Ok() on a valid TCON0 read.
  Status getSoftwareShutdown(bool& enabled);

  /// Apply a common terminal connection preset.
  /// @param mode Named terminal preset. TerminalMode::Custom is rejected.
  /// @return Status::Ok() after TCON0 is updated.
  Status setTerminalMode(TerminalMode mode);

  /// Decode the current TCON0 register into a terminal mode.
  /// @param mode Receives the best-fit decoded terminal preset.
  /// @return Status::Ok() on a valid TCON0 read.
  Status getTerminalMode(TerminalMode& mode);

  /// Read and decode TCON0.
  /// @param status Receives terminal bit states and decoded mode.
  /// @return Status::Ok() on a valid TCON0 read.
  Status readTerminalStatus(TerminalStatus& status);

  /// Read both implemented registers in sequence.
  /// Register readback proves volatile register contents only. It does not prove
  /// physical analog movement when WLAT, SHDN, or external circuitry overrides output.
  /// The caller's snapshot is updated only after both reads succeed.
  /// @param snapshot Receives Wiper 0 and TCON0 values.
  /// @return Status::Ok() only if both reads succeed.
  Status readSnapshot(RegisterSnapshot& snapshot);

  /// Sanitize TCON for writes by forcing reserved bits [7:4] to 1.
  /// @param value Requested raw TCON0 value.
  /// @return TCON0 value with reserved upper bits set.
  static constexpr uint8_t sanitizeTcon(uint8_t value) {
    return static_cast<uint8_t>(value | cmd::TCON_RESERVED_MASK);
  }

  /// Decode a sanitized TCON value.
  /// @param value Raw or sanitized TCON0 value.
  /// @return Decoded terminal status and best-fit terminal mode.
  static TerminalStatus decodeTcon(uint8_t value);

  // =========================================================================
  // Register Access (Direct)
  // =========================================================================

  /// Read a documented volatile register directly.
  /// A transport failure can leave the address pointer unknown. A rejected
  /// response preserves a known selection only for the same register.
  /// @param reg Register address; only implemented volatile registers are accepted.
  /// @param value Receives the raw register byte.
  /// @return Status::Ok() on a valid register read.
  Status readRegister(uint8_t reg, uint8_t& value);

  /// Write a documented volatile register directly.
  /// @param reg Register address; only writable volatile registers are accepted.
  /// @param value Raw value. TCON0 writes are sanitized.
  /// @return Status::Ok() after the write is ACKed and cached. Ambiguous transport failures
  /// mark affected volatile cache unknown and set hardwareStateUncertain().
  Status writeRegister(uint8_t reg, uint8_t value);

  /// Send several commands in one transfer without a Stop between them
  /// (DS20005304B 7.4.2, 7.6, 7.7). The chip carries out each command at its own
  /// acknowledge, so the group is not atomic: the output passes through every
  /// value in between. The whole group is checked before anything is sent.
  /// After a failure none, the first ones or all of them are done. The transfer
  /// does not tell how many, so each register of the group is unproven. The
  /// group is never repeated.
  /// @param commands Commands in their order. TCON values are sanitized.
  /// @param count Number of commands. A write takes two bytes, a step one, all
  /// together at most cmd::MAX_COMMAND_CHUNK.
  /// @return Status::Ok() when every command was acknowledged, or INVALID_PARAM
  /// without traffic, with the index of the first wrong command as detail, or
  /// STATE_UNKNOWN without traffic when a step needs an unproven wiper.
  Status sendCommands(const RegisterCommand* commands, size_t count);

  /// Read one register several times in one transfer (DS20005304B 7.5.2).
  /// The chip keeps the selected register, so every value is a new reading of it.
  /// @param reg Register address; only implemented volatile registers are accepted.
  /// @param values Receives count bytes, changed only after success.
  /// @param count 1 to cmd::MAX_READS. The transport receives two bytes for each.
  /// @return Status::Ok() when every value has the format of this register.
  Status readContinuous(uint8_t reg, uint8_t* values, size_t count);

  /// Read the register addressed by the device's current address pointer.
  /// With a known selection, validate and verify that register. With an
  /// unknown selection, check only the frame and return its low byte without
  /// updating caches, identifying the register or clearing write uncertainty.
  /// An answer that is not valid for the known selection ends this knowledge.
  /// @param value Receives the raw byte read using the last-address format.
  /// @return Status::Ok() on a valid readback.
  Status readLastAddress(uint8_t& value);

  // =========================================================================
  // General Call Helpers
  // =========================================================================

  /// Broadcast a Wiper 0 write using the General Call address.
  /// Requires Config::allowGeneralCall. General Call is unsafe on shared buses
  /// without isolated-bus evidence or documented risk acceptance.
  /// On ACK, the local Wiper cache is marked unknown because ACK is not device-specific.
  /// Call invalidateDeviceState() on the drivers of the other devices.
  /// @param code Raw wiper code to broadcast.
  /// @return Status::Ok() if the broadcast write was ACKed by the bus.
  Status generalCallWriteWiper(uint8_t code);

  /// Broadcast a TCON0 write using the General Call address.
  /// Requires Config::allowGeneralCall. General Call is unsafe on shared buses
  /// without isolated-bus evidence or documented risk acceptance.
  /// On ACK, the local TCON cache is marked unknown because ACK is not device-specific.
  /// Call invalidateDeviceState() on the drivers of the other devices.
  /// @param value Raw TCON0 value; reserved bits are sanitized before broadcast.
  /// @return Status::Ok() if the broadcast write was ACKed by the bus.
  Status generalCallWriteTcon(uint8_t value);

  /// Broadcast a Wiper 0 increment using the General Call address.
  /// Requires Config::allowGeneralCall. General Call is unsafe on shared buses
  /// without isolated-bus evidence or documented risk acceptance.
  /// On ACK, the local Wiper cache is marked unknown because ACK is not device-specific.
  /// Call invalidateDeviceState() on the drivers of the other devices.
  /// @return Status::Ok() if the broadcast command was ACKed by the bus.
  Status generalCallIncrementWiper();

  /// Broadcast a Wiper 0 decrement using the General Call address.
  /// Requires Config::allowGeneralCall. General Call is unsafe on shared buses
  /// without isolated-bus evidence or documented risk acceptance.
  /// On ACK, the local Wiper cache is marked unknown because ACK is not device-specific.
  /// Call invalidateDeviceState() on the drivers of the other devices.
  /// @return Status::Ok() if the broadcast command was ACKed by the bus.
  Status generalCallDecrementWiper();

private:
  // Transport wrappers
  Status _i2cWriteReadRaw(uint8_t addr, const uint8_t* txBuf, size_t txLen,
                          uint8_t* rxBuf, size_t rxLen);
  Status _i2cWriteRaw(uint8_t addr, const uint8_t* buf, size_t len);
  Status _writeState(uint8_t addr, const uint8_t* buf, size_t len, bool wiperAffected,
                     bool tconAffected);

  // Register helpers
  Status _readRegisterRaw(uint8_t reg, uint8_t& value);
  Status _readRegisterTracked(uint8_t reg, uint8_t& value);
  Status _readLastAddressTracked(uint8_t& value);
  Status _writeRegisterTracked(uint8_t reg, uint8_t value);
  Status _sendWiperStepCommand(cmd::Command command, uint8_t steps);
  Status _generalCallWrite(uint8_t commandByte, const uint8_t* data);
  Status _checkFrame(const uint8_t* rx, uint8_t reg, bool regKnown) const;
  Status _readFramesRaw(uint8_t reg, uint8_t* rx, size_t frames);

  struct ActiveJob {
    JobSnapshot snapshot;
    Terminal terminal = Terminal::A;
    bool terminalEnabled = false;
    uint8_t target = 0;
    uint8_t remainingSteps = 0;
    DriverState recoverStart = DriverState::UNINIT;
  };

  /// What the driver knows about the registers of the chip.
  struct RegisterTrust {
    bool wiperKnown = false;
    bool tconKnown = false;
    bool pointerKnown = false;
    bool wiperUnproven = false;  ///< Changed or lost in an unknown way, needs a read or a write.
    bool tconUnproven = false;
    Status error = Status::Ok(); ///< Why a register is unproven.
  };

  // Poll-job helpers
  Status _startJob(JobType type, bool outputChanging, uint8_t instructionsPlanned);
  Status _startStepJob(JobType type, uint8_t steps);
  Status _pollJobOneInstruction();
  bool _jobRunsSingleInstructionPerPoll() const;
  void _completeJob(const Status& st);
  Status _jobBusyStatus() const;

  // Validation and state helpers
  static bool _isValidAddress(uint8_t address);
  static bool _isValidResistanceOption(ResistanceOption option);
  static bool _isValidRegister(uint8_t reg);
  static bool _isValidWiperCode(uint8_t code, Resolution resolution);
  static Status _presenceReadFailureStatus(const Status& st);
  static uint8_t _terminalMask(Terminal terminal);
  static uint8_t _applyTerminalBit(uint8_t tcon, uint8_t mask, bool enabled);
  static bool _tconForMode(TerminalMode mode, uint8_t& tcon);
  void _syncRegister(uint8_t reg, uint8_t value);
  void _acceptReadback(uint8_t reg, uint8_t value, const Status& st);
  void _predictSteps(cmd::Command command, uint8_t steps);
  Status _checkStepStart(uint8_t steps) const;
  static bool _isAmbiguousStateWriteFailure(const Status& st);
  void _markUnproven(const Status& reason, bool wiper, bool tcon);

  // Health management
  void _restoreRecoveryLatch(DriverState start);
  Status _updateHealth(const Status& st);
  Status _recordFailure(const Status& st);
  uint32_t _nowMs() const;

  Config _config;
  bool _initialized = false;
  DriverState _driverState = DriverState::UNINIT;

  uint32_t _lastOkMs = 0;
  uint32_t _lastErrorMs = 0;
  Status _lastError = Status::Ok();
  uint8_t _consecutiveFailures = 0;
  uint32_t _totalFailures = 0;
  uint32_t _totalSuccess = 0;

  RegisterTrust _trust;
  uint8_t _cachedWiper = 0;
  uint8_t _cachedTcon = cmd::TCON_DEFAULT;
  uint8_t _addressPointer = cmd::REG_WIPER0;

  ActiveJob _job;
};

}  // namespace MCP45HVX1
