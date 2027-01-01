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
- Programs that talk to the example console need its new commands, see
  "Changed" and "Removed". Every write needs `confirm`, and `wiper mid` is the
  power-on code, `0x3F` for MCP45HV31 or `0x7F` for MCP45HV51. `frac 0.5` gives
  `0x40` and `0x80`.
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
- Tests of the tools and a strict Doxygen public API check.
- `examples/README.md`, a list of all console commands in the README, and a PC
  test of the shipped console with a model of the chip (`native_console`).
- `docs/hil/bench.example.json`, the description of a board for the test runner, and
  `tools/test_mcp45hvx1_plan.py`, which runs the whole test plan against the console
  with a model of the chip: on good boards, with one fault each, and stopped in the
  middle.
- New console commands: `off` opens A, W and B in every state, `set` moves the
  wiper with open terminals and connects them only after the wiper was read back,
  `config` reads both registers from the chip, and `status`, `result`, `cancel`,
  `invalidate`, `send`, `reg <reg> <count>`, `probe <addr>`, `help <group>`.

### Changed

- The console is new and the same on Arduino and ESP-IDF. It is on the shared
  parts in `examples/common/testkit/`. Every command ends with one line that has
  code, detail and effect, a program can send requests with a checksum, and a long
  command does not block the input. After a write it reads both registers and says
  `verified=yes` only if they have the wanted values. Before a write it reads them too:
  if the chip does not have the last known values, it may have restarted with all
  terminals connected. Then nothing is written and the end says `REGISTER_MISMATCH`.
  The next command works again. The driver code `BUSY` is shown
  as `DRIVER_BUSY`, because `BUSY` means that another command runs.
- The hardware test runner is new: `tools/run_mcp45hvx1_hil.py`, a table of cases on
  the shared runner in `tools/testkit/`. It sends the commands of the console on both
  frameworks, compares both registers after each change, puts them back and gives one
  verdict with an exit code. The wiper moves only while A, W and B are open. A
  restart, a late or missing answer, a wrong read-back or a register that is not back
  can no longer pass. Board, address and part come from a bench file.
  `tools/run_hil_mcp45hvx1.py` with its options and verdicts is gone.
- These console commands do something else than before:

  | Command | Before | Now |
  | --- | --- | --- |
  | Every command that moves the wiper, changes TCON or sends a General Call | Ran at once, General Call after `gc arm` | Needs `confirm` at its end |
  | `iface_reset` | Ran at once | Second name of `busrecover confirm`, because other devices see the clocks |
  | `addr <a>`, `variant <v>` | Started the driver again | Only select, then `init` |
  | `begin` | Took address and resolution | Second name of `init`, without values. It starts with `addr`, `variant` and `rab` |
  | `cfg` | Remembered settings | Second name of `config`, reads the chip |
  | `dump` | Also read with the last address | Second name of `read`. `last` reads with the last address |
  | `state` | One line of the state | Second name of `health`. `status` has the short form |
  | `inc`, `dec` | One step without a number | Need the number |
  | `stress`, `stress_mix` | 1 to 255, 8 without a number | 1 to 100000, need the number |
  | `stress_mix` | Changed wiper and terminals together | Opens the terminals first and connects them only at the end |
  | `selftest output` | Moved the wiper with the terminals as they were | Opens the terminals first, connects them only with the wiper at its old place |
  | Any command while another one runs | Was accepted | `BUSY`, `status`, `result`, `cancel` and `off` still work |

- The examples take address and part from the build defines
  `MCP45HVX1_I2C_ADDRESS` and `MCP45HVX1_BITS` in `examples/common/BoardConfig.h`.
- The ESP-IDF example moved from `examples/espidf_basic` to
  `examples/esp_idf/basic`. The component now also has `examples/common`, which
  this example needs.
- The component manifest accepts ESP-IDF 5.5.5 or newer instead of 6.0.1 or
  newer. CI builds the example with 5.5.5 and 6.1 for both targets.
- The examples run I2C at 380 kHz instead of 400 kHz, because the ESP32 holds SCL
  low for less than the 1300 ns of Fast mode at 400 kHz.
- The Arduino monitor uses DTR on the ESP32-S2, whose console needs it.
- The version shows the full commit hash, also on ESP-IDF, and `unknown` instead of
  `clean` when Git fails. Both are `unknown` if the library lies inside of another
  repository.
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
- Console commands `?` (use `help`), `verbose`, `errata` (see
  the [device reference](docs/DEVICE_REFERENCE.md)), `zero`, `mid`, `max` (use
  `wiper zero`, `wiper mid`, `wiper max`), `wiper percent`, `wiper fraction` (use
  `frac`), `frac` without a value (use `read`), `tcon default` (use `defaults` or
  `tcon 0xFF`), `term <a|w|b>`, `mode` and `shutdown` without a value (use `tcon`),
  `raw` (use `read`), `raw write` (use `wreg`), `gc arm`, `gc disarm` and
  `selftest safe` (use `selftest`).
- Console values that were second names: `502`, `103`, `503`, `104` and plain ohms
  such as `5000` of `rab`, `potentiometer`, `b-w`, `a-w`, `rheostat-bw`,
  `rheostat-aw`, `floating` and `wiper-floating` of `mode`, `7bit`, `bits7`,
  `mcp45hv31` and the same for 8 bits of `variant`, and `yes`, `true`, `no` and
  `false` instead of `on` and `off`. Upper case is refused.
- The own I2C and console helpers of the examples (`I2cTransport.h`,
  `I2cScanner.h`, `CliShell.h`, `CliStyle.h`, `HealthView.h`, `BuildConfig.h` and
  `Log.h`). `examples/common/Mcp45hvx1Bus.h` has the callbacks for both frameworks.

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
- The example callbacks report a missing acknowledge and a short read of a
  transfer as `I2C_ERROR`, because they cannot tell the phase, and report a bus
  that did not start or stays low.
- Contract checks handle comments and literals correctly.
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
