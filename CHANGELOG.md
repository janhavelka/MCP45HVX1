# Changelog

All notable changes are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

The manifests target **2.0.0**. The latest published version is **v1.1.0**.
These changes remain pre-production. Earlier read-only hardware runs do
not qualify this revision for analog accuracy, high-voltage use or General
Call safety. See the [hardware validation record](docs/MCP45HVX1_HARDWARE_VALIDATION.md).

### Migration from 1.1.0

- Rebuild dependent firmware after removing the obsolete address fields
  listed below. Use the 7-bit address `0x3C..0x3F` selected by A1/A0.
- `OFFLINE` is a label now and refuses no call. Code that waited for an error
  before it called `recover()` must look at `state()`. `Err::BUSY` only means
  that a poll job is active.
- Handle `Err::STATE_UNKNOWN` of wiper steps: read or write the wiper, then
  step again. It comes after a failed wiper write, a failed step, a read that
  shows a restart of the chip, or `invalidateDeviceState()`.
- Update Arduino CLI scripts that use `mid`. Both examples now select the
  power-on Wiper code, `0x3F` for MCP45HV31 or `0x7F` for MCP45HV51.
  Use `frac 0.5` for the rounded half-scale codes `0x40` and `0x80`.
- Preserve transport errors when a command may have reached the device.
  Use `I2C_ERROR` if the adapter cannot distinguish the failure. See the
  [API contract](docs/MCP45HVX1_API_CONTRACT.md) for callback requirements.

### Added

- `invalidateDeviceState()`: tells the driver that the chip may have restarted.
  It sends nothing and makes Wiper, TCON and the address pointer unknown.
- `Err::STATE_UNKNOWN` as value 16. `Err::OFFLINE` keeps value 15, but no call
  returns it.
- `sendCommands()`: several writes and steps in one transfer without a Stop
  between them. The chip carries them out one by one, so a failed group can be
  partly done.
- `readContinuous()`: one register up to 32 times in one transfer.
- A table of all calls that write in the class documentation, and a table of
  the chip functions in the README. `tools/check_driver_tables.py` compares both,
  and the literal test of all constants, with the code.
- Native regressions for register selection, pending write verification,
  configuration reuse, recovery, command framing and both resolutions.
- Host-side CLI and tooling tests, a strict Doxygen public API check and
  a compile-time check that the Wire buffer holds at least 64 bytes.

### Changed

- One read that differs from the last known value, or an answer that is not
  valid for its register, ends the trust in both registers. Before, the other
  cached value stayed valid after a restart of the chip.
- A complete write to an unproven register proves it. Before, only a read did.
- `hardwareStateUncertainError()` can also say that a read differed or that the
  application invalidated the state.
- `probe()` no longer ignores a wiper that differs from its last known value. It
  still changes no counter and no driver state.
- `BUSY` from a callback means that nothing was sent. It no longer counts as a
  failure.
- Documented register and current-limit assumptions, including the
  DS80000649B Issue 1 shared-bus hazard, in the
  [device reference](docs/DEVICE_REFERENCE.md).
- Consolidated past hardware run summaries in the hardware validation record.
  The [release checklist](docs/MCP45HVX1_RELEASE_CHECKLIST.md) requires CI for
  each release commit and the tag, plus inspection of the unpacked package.
- Limited build timestamp and Git metadata defines to project sources so
  PlatformIO can reuse compiled framework objects.
- Updated author and maintainer metadata for THYMOS Solution s.r.o. and
  Jan Havelka.

### Removed

- `Config::allowAlternateAddressRange`, `DeviceInfo::usingAlternateAddressRange`,
  `cmd::ALT_MIN_ADDRESS`, `cmd::ALT_MAX_ADDRESS` and the `addr_alt` CLI command.
- `cmd::MIN_REGISTER` and `cmd::MAX_REGISTER`. Use `cmd::REG_WIPER0` and
  `cmd::REG_TCON0` for the two implemented register addresses.
- Completed prompts, historical audit reports and unused example and test
  helpers. Hardware evidence remains in the validation record.

### Fixed

- Recovery from DEGRADED now waits for both reads before reporting READY.
  A local TCON rejection leaves the driver DEGRADED with zero consecutive failures.
- Polling a completed job now reports zero attempted instructions. The final
  status and saved result stay available.
- A failed or malformed addressed read can no longer make `readLastAddress()`
  update the wrong cache or falsely verify a pending write. An unknown
  selection stays unknown across receive-only reads.
- `begin()` copies its input before resetting state, so
  `dev.begin(dev.getConfig())` preserves callbacks and startup policy.
- Optional startup writes account for terminal reconnections and software
  shutdown. `restorePowerOnDefaults()` writes Wiper before reconnecting
  terminals through TCON.
- Local callback rejections leave health counters unchanged.
- Polling without a job returns `INVALID_PARAM`. Zero-step jobs publish their
  own completed result, and subsequent polls retain the final status.
- The example transports preserve ambiguous NACKs and short reads as
  `I2C_ERROR`. The Arduino adapter also closes short writes, bounds the
  Wire timeout and reports bus initialization and reset failures.
- Both CLIs enforce argument bounds and accept the same terminal-mode
  aliases. Arduino verifies both restored registers and reports its restore
  flag separately. ESP-IDF handles fragmented and oversized console input
  and reports the current `verbose` setting when queried.
- Contract checks handle comments and literals correctly. The hardware
  test runner recognizes detailed help and ambiguous transport errors.
- The HIL runner recognizes both CLI variant formats, skips writes when
  resolution is missing or inconsistent, and reports interrupted restores
  as uncertain. Dry runs use the live safe sequence without counting
  planned commands as sent.
- The PlatformIO archive includes the `Doxyfile` required by the version
  generator. The generator handles quoted and unquoted manifest versions,
  preserves the trailing newline and leaves files untouched on import.

## [1.1.0] - 2026-08-05

### Added

- Added table-driven `help <command>` / `? <command>` lookup with canonical
  aliases, colored safety classifications, syntax, examples, Arduino/native
  CLI parity guards, and safe HIL coverage.
- Added a targeted ESP32-S2 COM9 `PASS_SAFE_ONLY` report with 31 executed
  checks, zero failures, and final READY MCP45HV51 state at `0x3C`.
- Added Doxygen validation with warnings treated as errors to GitHub Actions.

### Changed

- Upgraded Arduino example builds from pioarduino `platform-espressif32`
  `54.03.20` (Arduino-ESP32 3.2.0 / ESP-IDF 5.4.1) to `55.03.311`
  (Arduino-ESP32 3.3.11 / ESP-IDF 5.5.5).
- Pinned PlatformIO Core 6.1.19 in CI and centralized its cache key version.
- Updated official checkout, cache, and Python setup actions to their Node 24
  majors so GitHub-hosted CI does not depend on the deprecated Node 20 runtime.
- Removed the forced PSRAM macro and original-ESP32 PSRAM cache workaround from
  the declared no-PSRAM ESP32-S3 target.
- Excluded repository-local `.pio` content explicitly from all source filters.
- Added Arduino-ESP32 and ESP-IDF versions to the Arduino CLI `version` output
  for build and HIL provenance.
- Consolidated the documentation around the maintained README, device
  reference, API contract, hardware-validation procedure, release checklist,
  ESP-IDF notes, datasheets, and compact HIL evidence summaries.
- Made repository HIL report copies explicit through `--report-file`, omitted
  repetitive benchmark/soak rows from human reports, and renamed the hard-coded
  `8-hour soak` feature label to the duration-neutral `Safe-only soak`.
- Made the README quick start read-only after initialization and documented the
  legacy `tick()` hook as unnecessary for new code.
- Reworked example logging macros to remain standard C++17 when a log message
  has no format arguments.
- Added a portable Windows PlatformIO wrapper and aligned the aggregate
  validator and maintained contributor/release instructions with it.

### Removed

- Removed completed prompt files, one-off hardening/release summaries, and the
  duplicate implementation manual after merging their durable information into
  the maintained documentation and changelog.
- Removed unused `CommandHandler` and `HealthDiag` helpers, the include-only
  `TransportAdapter` and `BusDiag` wrappers, duplicate status/rate formatters,
  and an unused second I2C recovery implementation from the examples.
- Removed two private transport/register helpers that had no callers.
- Cleared generated build/cache output, duplicate local HIL staging bundles,
  and roughly 21 MB of repetitive command-by-command Markdown rows while
  preserving compact HIL provenance and result summaries.

**Validation**

- Passed all 74 native tests, the aggregate repository validator, package
  creation, and clean ESP32-S2/ESP32-S3 Arduino builds on pioarduino
  `55.03.311`.
- Passed warning-free Doxygen generation and the HIL parser/self-tests.
- The targeted COM9 run completed `PASS_SAFE_ONLY`; output-changing and
  physical hardware gates remained disabled.

**Known Limits**

- This remains a pre-production software package. It does not claim analog
  accuracy, high-voltage safety, production readiness, or General Call safety.
- Output-changing, SHDN/WLAT, address-matrix, rail-cycle, physical fault,
  analog, and high-voltage evidence gates remain open.

## [1.0.0] - 2026-06-30

### Added

- Hardware-uncertainty tracking for ambiguous failed Wiper/TCON/raw/General
  Call state-changing writes, including cache invalidation, public snapshot
  fields, and readback-only clearing.
- Poll-chunked job APIs for one-instruction Wiper writes, bounded snapshot
  readback, visible terminal read-modify-write sequencing, chunked Wiper step
  commands, and recovery readback.
- HIL evidence tooling in `tools/run_hil_mcp45hvx1.py` with safe read-only
  defaults, explicit output-changing opt-ins, General Call isolated-bus gating,
  SHDN/WLAT operator prompts, restore checks, and attachable evidence bundles.
- GitHub Actions coverage for ESP32-S3/ESP32-S2 PlatformIO builds, native
  tests, guard scripts, package validation, version checks, and pure ESP-IDF
  `esp32s2`/`esp32s3` matrix builds.
- Maintained documentation set: docs index, API contract, hardware validation
  template, release checklist, ESP-IDF port notes, hardening summary, and
  v1.0.0 release notes.

### Changed

- Made optional `begin()` startup Wiper/TCON writes explicitly opt-in,
  readback-first, visible after failure, and recoverable through normal
  readback/recovery paths.
- Gated core General Call helpers behind explicit `Config::allowGeneralCall`
  opt-in while keeping diagnostic CLI General Call commands behind one-shot
  operator arming and warnings.
- Aligned the device model and documentation with datasheet-driven
  MCP45HV31/MCP45HV51 resolution/POR defaults, Wiper/TCON registers, TCON
  reserved bits, SHDN/WLAT physical semantics, POR/BOR timing, and DS80000649B
  errata gates.
- Updated package/export rules so normal packages include headers, source,
  examples, metadata, and selected current docs while excluding generated
  archives, local build output, tests, tools, prompts, CI metadata, large PDFs,
  HIL reports, and extracted reference markdown.
- Simplified `docs/` around maintained API, device reference, ESP-IDF,
  hardware validation, release checklist, hardening summary, and release notes.

### Fixed

- Clarified status, health, lifecycle, reset/probe/recover, callback lifetime,
  non-ISR, threading, and deleted copy/move contracts.
- Completed native ESP-IDF CLI behavioral parity: bounded command parsing,
  functional `color on|off`, real `selftest output`, read-only `stress`,
  state-restoring `stress_mix`, state/health/cfg parity, null-handle guards,
  raw-write warnings, and General Call warning/argument parity.
- Strengthened native tests, fault-injection coverage, generated-artifact
  checks, Arduino/ESP-IDF CLI contract guards, stale-placeholder guards, and
  ESP-IDF native-boundary checks.

**Validation**

- Added bundled safe-only ESP32-S2 HIL evidence: one 1-hour panic-repro run and
  one 8-hour safe-only soak.
- The 8-hour run finished `PASS_SAFE_ONLY` with `183221 / 183221 / 0` soak
  commands, worst latency `0.188 s`, and final driver state READY with zero
  failures.
- Release tag CI for `v1.0.0` passed after the tag was pushed, including
  PlatformIO ESP32-S2/ESP32-S3 builds, native tests, package validation, and
  pure ESP-IDF `esp32s2`/`esp32s3` builds.

**Known Limits**

- This is a pre-production software package. It does not claim production
  readiness, hardware validation, high-voltage safety, analog accuracy, General
  Call safety, or industry readiness.
- Output-changing, General Call, SHDN, WLAT, rail-cycle, fault-injection,
  analog, and high-voltage checks were not run and remain separate evidence
  gates.
- Production-readiness claims remain blocked until the hardware validation
  checklist evidence is complete.
