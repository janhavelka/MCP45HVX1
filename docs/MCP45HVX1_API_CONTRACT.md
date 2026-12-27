# MCP45HVX1 API Contract

This contract describes the unreleased 2.0.0 API. See the
[migration notes](../CHANGELOG.md#unreleased) for changes since v1.1.0.

## Scope

Software tests and static guards verify transport framing, status propagation,
cache behavior, and CLI contracts. They cannot prove output-changing analog
behavior, analog accuracy, high-voltage safety, WLAT/SHDN physical output
behavior, rail-cycle behavior, fault recovery on a physical fault fixture, or
General Call safety on a shared bus. Those gates live in
[`MCP45HVX1_HARDWARE_VALIDATION.md`](MCP45HVX1_HARDWARE_VALIDATION.md).

## Status Codes

`Err` values returned by the core. The enum is append-only; existing values do
not change.

| Code | Meaning |
|---|---|
| `OK` | Operation succeeded |
| `NOT_INITIALIZED` | `begin()` has not been called, or `end()` has been |
| `INVALID_CONFIG` | A `Config` field is missing or invalid |
| `INVALID_PARAM` | Invalid argument, unsupported register address or missing job when polling |
| `UNSUPPORTED` | The operation is disabled by configuration or has no callback |
| `BUSY` | A poll job is active |
| `OFFLINE` | The driver is latched offline; recovery is required |
| `IN_PROGRESS` | `pollJob()` has work remaining; call it again |
| `DEVICE_NOT_FOUND` | Presence check saw a definite address NACK |
| `REGISTER_MISMATCH` | Readback violates the register format, resolution or required power-on defaults |
| `I2C_NACK_ADDR` | Transport reported an address NACK |
| `I2C_NACK_DATA` | Transport reported a data-byte NACK |
| `I2C_TIMEOUT` | Transport reported a transaction timeout |
| `I2C_BUS` | Transport reported a bus error (arbitration loss, stuck line) |
| `I2C_ERROR` | Transport reported an unclassified I2C failure |
| `TIMEOUT` | Generic timeout reported by a transport callback |

`Status::ok()` tests for `OK`; `Status::inProgress()` tests for `IN_PROGRESS`.
`Status::detail` carries a transport-specific value and `Status::msg` a static
string the driver never owns.

During the presence reads in `begin()` and `probe()`, the core maps a definite
address NACK to `DEVICE_NOT_FOUND`. Other failures, including NACKs during
optional startup writes, retain the transport status and detail.

An adapter must preserve uncertainty when its framework cannot distinguish
address and data NACKs. ESP-IDF 6.0.1 combines these into
`ESP_ERR_INVALID_RESPONSE`; the example maps a transmit/combined-transfer NACK
to `I2C_ERROR`, retaining the native detail. The same native response can
also wrap an internal transaction timeout, including on receive-only calls,
so that response never proves an address NACK. ESP32 Wire combines write NACK causes and exposes
only a byte count for reads; its example reports ambiguous NACKs and short
reads (including zero bytes) as `I2C_ERROR`. Thus `DEVICE_NOT_FOUND` is not
guaranteed from either example's combined `begin()`/`probe()` read. No extra
probe or retry attempts to reconstruct a failed transaction's history.

## Transport Ownership

- Core code under `include/` and `src/` is framework-neutral.
- The driver never owns `Wire`, ESP-IDF I2C buses, GPIO pins, FreeRTOS tasks,
  interrupts, mutexes, rail sequencing, or bus-reset policy.
- Applications provide `Config::i2cWrite`, `Config::i2cWriteRead`, and optional
  `Config::busReset` callbacks.
- The write callback must support up to `cmd::MAX_COMMAND_CHUNK` (64) bytes
  per INC/DEC transaction. This is a driver work/buffer bound, not a silicon
  limit. Both supplied adapters support it; smaller transports must reject
  oversize requests before bus access with `INVALID_PARAM`.
- `i2cUser`, `controlUser`, and `timeUser` are non-owning context pointers and
  must outlive every driver call that may use them.

## Thread And ISR Model

- Public APIs are synchronous and may block inside application-supplied I2C
  callbacks.
- Public APIs are not ISR-safe.
- The driver does not provide internal locking. Use one task/thread per driver
  instance or serialize access externally.
- Callback code must implement its own timeout, bus arbitration, and recovery
  policy.

## Address, Variant, And RAB Policy

- The documented address range is `0x3C..0x3F` (DS20005304B §6.2.4,
  Table 6-2).
- Pass the unshifted address to `Config::i2cAddress`. All other addresses
  are rejected. See the [addressing guide](DEVICE_REFERENCE.md#i2c-addressing).
- MCP45HV31 is modeled as 7-bit / 128 taps with POR/BOR Wiper default `0x3F`.
- MCP45HV51 is modeled as 8-bit / 256 taps with POR/BOR Wiper default `0x7F`.
- RAB selection is used for nominal helper math and terminal-current limits. It
  does not measure the actual resistor value, tolerance, leakage, INL/DNL, or
  board loading.

## Volatile Wiper/TCON State

- The implemented volatile registers are Wiper0 `0x00` and TCON0 `0x04`.
- TCON reserved bits `[7:4]` are forced high on writes and expected high on
  readback.
- Register readback verifies volatile register contents only. It does not prove
  physical analog output movement when WLAT is high, SHDN is asserted, or
  external circuitry overrides the terminal output.
- `writeWiperFraction()` rejects NaN and values outside `0.0..1.0`; it does not
  clamp output-changing requests.

## Address Pointer And Last-Address Reads

The device can accept the register command before a combined read times out.
It retains the selected address across Stop and repeated Start (DS20005304B
§7.5, Figures 7-4 and 7-5, note 3). The driver treats the pointer as unknown
after an addressed read fails in transport. A local rejection before I2C
leaves it unchanged. The `i2cWriteRead` callback must reserve `INVALID_CONFIG`,
`INVALID_PARAM`, `NOT_INITIALIZED` and `UNSUPPORTED` for those local rejections.
If the command may have reached the device, report the transport error or
`I2C_ERROR` when the cause is unknown.

A malformed response cannot establish a selection. It preserves a previously
known selection only when the attempted register was already selected.
These rules apply to both tracked reads and the raw read in `probe()`.

`readLastAddress()` receives two bytes without sending a command. It checks
the MSB when `requireReadMsbZero` is enabled. If `addressPointerKnown` is
true, it also validates the selected register and a successful read verifies
that register's cache. Otherwise it returns the low byte without assigning it
to either register. Both caches, their known flags and pending write checks
stay unchanged. The pointer remains unknown until an operation establishes
the selection again, such as a successful addressed read.

## Uncertainty Model

If a state-changing write reaches I2C and then fails ambiguously, the driver
preserves the original `Status`, marks affected cache entries unknown, and sets
`hardwareStateUncertain()`.

Uncertainty applies to Wiper/TCON/output-changing paths, including:

- Wiper writes, `writeWiperFraction()`, increments and decrements
- TCON writes, terminal helpers, and TCON software-shutdown helpers
- raw writes to Wiper0/TCON0
- reset/default helpers that write volatile state
- General Call Wiper/TCON/write/step helpers

Validation failures before I2C access do not set uncertainty. Address NACK and
device-not-found results are treated as no device accepting the transaction and
do not set uncertainty. Timeouts, bus errors, data NACKs, and generic I2C errors
after an attempted write can leave physical state uncertain.

Within a session, clear uncertainty with either of the following.

- a successful readback of each affected volatile register, or
- a successful `recover()`/readback path that verifies all unknown affected
  volatile state.

`resetI2cState()` does not clear uncertainty. Both `end()` and a new `begin()`
discard the previous session's cache, health, uncertainty and job state,
even during an active job. Neither rolls back any writes already sent.

## Begin And Startup Writes

`begin()` copies its argument before resetting driver state. It then validates
the configuration and reads Wiper/TCON before any optional startup write.
`dev.begin(dev.getConfig())` is supported and repeats the configured startup
checks and any explicitly enabled writes. The default configuration is read-only.

`Config::writeInitialTcon` enables a write of `initialTcon`.
`Config::writeInitialWiper` enables a write of `initialWiperCode`.
Setting the values alone leaves writes disabled. `requirePowerOnDefaults`
checks both original values before either write.

When both writes are requested, `begin()` uses the TCON readback to order
them. It writes the wiper before leaving software shutdown or enabling any
previously disconnected terminal. For shutdown, unchanged topology, and changes
that only disconnect terminals, it writes TCON first. Partial reconnections use the
same rule as a full reconnection. These two writes cannot make an arbitrary
live circuit transition atomic or override SHDN/WLAT; applications still own
external isolation and analog sequencing.

If an optional startup write fails after attempted I2C access, `begin()` returns
the original error and preserves enough runtime state for `readWiper()`,
`readTcon()`, `readSnapshot()`, or `recover()` to inspect possible side effects.

## Probe, Reset, And Recover

- `probe()` performs a raw Wiper read. It can change the address pointer but
  leaves health counters, register caches, pending verification and driver
  state unchanged.
- `resetI2cState()` returns `UNSUPPORTED` if no reset callback is configured.
  Once the callback starts, the address pointer is unknown even on failure.
  A successful reset leaves health and the OFFLINE latch unchanged.
- `recover()` does not call `busReset`. It performs tracked Wiper and TCON
  reads. Both must succeed before `recover()` returns OK and marks the driver
  READY.
- `restorePowerOnDefaults()` writes Wiper 0 first, then TCON0. The default TCON
  connects every terminal, so writing it first would connect the terminals
  while Wiper 0 still holds the previous code.
- Each successful tracked read refreshes its register independently. If the
  TCON read fails, the Wiper result stands and the TCON cache and any
  pending TCON verification retain their previous state.
- If recovery starts from OFFLINE and later fails, the OFFLINE latch is
  restored.

## State, Snapshots, And Helpers

- `readSnapshot(RegisterSnapshot&)` reads Wiper then TCON and updates the
  caller snapshot only after both reads succeed.
- `getSettings()` and `getSettings(SettingsSnapshot&)` expose the active
  copied config, lifecycle state, cache-known flags, address-pointer knowledge,
  health counters, and hardware-uncertainty status without issuing I2C traffic.
- `getConfig()` returns a `const Config&` to storage owned by the instance.
  The reference lasts for the instance's lifetime and reflects changes made
  by `begin()` and `end()`. Use `auto saved = dev.getConfig()` for a snapshot.
  Copies still refer to the same non-owning callbacks and user contexts.
- `state()` and `driverState()` return the same `DriverState`.
- `isInitialized()` reports whether runtime config/transport state is retained.
  A failed optional startup write may leave this true for diagnostics.
- `isOnline()` reports READY or DEGRADED even when a write still needs
  verification. OFFLINE blocks normal bus operations until recovery.
- `lastOkMs()`, `lastErrorMs()`, `lastError()`, `consecutiveFailures()`,
  `totalFailures()`, and `totalSuccess()` expose tracked health information.
  Local `INVALID_CONFIG`, `INVALID_PARAM`, `NOT_INITIALIZED`, and
  `UNSUPPORTED` results do not count as device failures, including when
  returned by a callback.
- `getDeviceInfo()` reports active address, configured resolution and RAB,
  max/default Wiper code, nominal resistance, ideal step, terminal-current
  limit.
- `siliconErrataInfo()` returns static DS80000649B release-gate information for
  CLI diagnostics and documentation; it is not proof that any physical silicon
  lot is unaffected.
- `maxWiperCode()`, `defaultWiperCode()`, `nominalResistanceOhms()`,
  `stepResistanceOhms()`, `maxTerminalCurrentMilliAmps()`,
  `resistanceBToWOhms()`, and `resistanceAToWOhms()` are static helper math or
  datasheet-limit helpers. Resistance helpers are ideal and exclude tolerance,
  wiper resistance, leakage, INL/DNL, temperature, and board loading.
- `sanitizeTcon()` forces reserved TCON bits `[7:4]` high before writes.
- `decodeTcon()` decodes a TCON byte into terminal bits and a best-fit terminal
  mode.

## Poll-Chunked Jobs

The core exposes an explicit job API for applications that need bounded I2C
work per owner-task poll:

- `startSetWiperJob(code)`
- `startReadSnapshotJob()`
- `startSetTerminalJob(terminal, enabled)`
- `startIncrementWiperJob(steps)`
- `startDecrementWiperJob(steps)`
- `startRecoverJob()`
- `pollJob(nowMs, maxInstructions)`
- `getJobSnapshot()`
- `getJobSnapshot(JobSnapshot&)`
- `jobActive()`

The legacy `tick()` function is retained as a deprecated, source-compatible
no-op. It does not advance jobs; applications must call `pollJob()` explicitly.

One register read or command-write chunk is one instruction. A zero budget
leaves an active job in progress without issuing I2C traffic. With a budget
of two or more, snapshot and recovery jobs can finish in one poll. These jobs read
Wiper and TCON as separate instructions. Terminal jobs expose the TCON
read-modify-write sequence as separate read and write instructions, or complete
after the read when the requested bit already matches. Wiper step jobs split
multi-step operations into bounded command chunks and run at most one chunk per
poll. A direct Wiper set job is a single output-changing instruction.

Polling before any job has been started, or after `begin()`/`end()` resets
the job state, returns `INVALID_PARAM`. Once a job completes, repeated polls
return its final status. A zero-step increment/decrement publishes its own
successful completed snapshot.

While a job is active, competing bus operations return `Err::BUSY` without
issuing I2C traffic. Local argument checks may reject a request earlier.
The lifecycle resets described above still apply.
`JobSnapshot` reports job type, active state,
output-changing classification, planned and completed instructions, the last
poll's attempted instruction count, final status, and completed readback
registers for snapshot/recover jobs.

Ambiguous output-changing job failures preserve the original failing `Status`,
mark affected cache entries unknown, and set hardware uncertainty using the
same rules as synchronous writes. Read-side failures stop the job at the first
failing instruction and do not mark hardware uncertainty by themselves.

`startRecoverJob()` is the only job accepted while OFFLINE. When it starts from
OFFLINE, the OFFLINE latch remains asserted after the first successful Wiper
read and clears only after the second TCON read succeeds.

## Raw Register And General Call Warnings

Raw writes and General Call helpers are output-changing. General Call frames are
broadcast and not device-specific; success does not prove the local device was
the only responder. A successful broadcast invalidates the affected cache
and address pointer. The core General Call helpers are disabled unless
`Config::allowGeneralCall` is explicitly true. When disabled, they return
`UNSUPPORTED` without issuing bus traffic or changing cache/uncertainty state.
The configuration gate is checked before the OFFLINE latch, so a disabled
helper reports `UNSUPPORTED` rather than `OFFLINE` even on an offline driver —
`recover()` cannot enable a helper that configuration disabled.
Production firmware must require isolated-bus evidence or a documented
shared-bus risk acceptance before enabling output-changing General Call use.

The interactive Arduino and ESP-IDF diagnostic examples opt into this core flag
because their CLI layer provides an additional one-shot `gc arm` gate and
operator warnings. Application bus managers should make their own explicit
policy decision rather than inheriting that example policy blindly.

## CLI Wiper Presets And Migration

Both diagnostic CLIs write these exact register codes. All three commands
can change the analog output and reject trailing arguments.

| Resolution | `zero` | `mid` (POR midpoint) | `max` |
|---|---:|---:|---:|
| 8-bit / MCP45HV51 | `0x00` | `0x7F` | `0xFF` |
| 7-bit / MCP45HV31 | `0x00` | `0x3F` | `0x7F` |

In Unreleased development after v1.1.0, Arduino `mid` changed from `0x80` to
`0x7F` (8-bit) and from `0x40` to `0x3F` (7-bit), matching the pre-existing
ESP-IDF behavior. Update
scripts that assert the old Arduino codes. `frac 0.5` still uses fractional
rounding and writes `0x80` / `0x40`; use it when that is the intended code.
Readback establishes register contents; SHDN/WLAT and external circuitry can
override the physical output.

## High-Voltage Safety

Software cannot enforce analog rail voltage, terminal current, load impedance,
thermal limits, or external circuit response. Use low-voltage safe-load testing
before high-voltage testing and measure P0A/P0W/P0B externally. Direct CLI
writes can leave the output changed. Capture the baseline before testing,
then restore and verify it or record the output as uncertain.
