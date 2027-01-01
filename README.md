# MCP45HVX1 Driver Library

[![CI](https://github.com/janhavelka/MCP45HVX1/actions/workflows/ci.yml/badge.svg)](https://github.com/janhavelka/MCP45HVX1/actions/workflows/ci.yml)

C++ driver for Microchip MCP45HV31 and MCP45HV51 high-voltage I2C digital
potentiometers. Read and write the volatile Wiper and TCON registers, step the
wiper, configure terminals and monitor communication failures. The core uses
no heap or framework APIs. Your application supplies the I2C callbacks and
owns the bus, pins, locking, timeouts and power sequencing.

**Version status.** The latest published version is **v1.1.0**. This page
describes the **unreleased 2.0.0** API on `main`. Review the
[migration notes](CHANGELOG.md#unreleased) for breaking changes.

| Part | `Config::resolution` | Taps | Valid codes | Power-on Wiper |
|---|---|---:|---|---|
| MCP45HV31 | `Resolution::Bits7` | 128 | `0x00..0x7F` | `0x3F` |
| MCP45HV51 | `Resolution::Bits8` | 256 | `0x00..0xFF` | `0x7F` |

Select the variant explicitly and use the 7-bit address `0x3C..0x3F` set by
the A1/A0 straps. The driver defaults to MCP45HV51 at `0x3C`.

> **Before connecting hardware.** Review the [device reference](docs/DEVICE_REFERENCE.md)
> and [hardware validation procedure](docs/MCP45HVX1_HARDWARE_VALIDATION.md).
> On affected Rev A1 silicon, traffic acknowledged by another client can be
> interpreted as commands even with General Call disabled. Microchip's
> DS80000649B Issue 1 workaround is a dedicated bus. Register readback cannot
> confirm physical output when SHDN, WLAT or external circuitry overrides it.
> Verify rails, terminal current and load limits externally. This software
> remains pre-production.

## Installation

In a **PlatformIO** project, add this dependency to the environment for
the published release. Replace `v1.1.0` with a reviewed commit SHA to use
an unreleased revision.

```ini
lib_deps =
  https://github.com/janhavelka/MCP45HVX1.git#v1.1.0
```

- **ESP-IDF** — Add the repository as a component and supply callbacks for
  your I2C master. See the [ESP-IDF guide](docs/IDF_PORT.md).
- **Manual** — Compile `src/MCP45HVX1.cpp` and add `include/` to the include
  path. Include `MCP45HVX1/MCP45HVX1.h` in your application.

## Quick Start

This read-only Arduino-ESP32 sketch uses the example adapter. Copy
`examples/common/I2cTransport.h` from the same revision as the driver
into your sketch directory. The adapter requires a Wire buffer of at least
64 bytes. Adapt GPIO 8 (SDA), GPIO 9 (SCL), the address and resolution to
your board. Ensure power and control pins are stable before initialization.

```cpp
#include <Arduino.h>
#include <Wire.h>
#include "MCP45HVX1/MCP45HVX1.h"
#include "I2cTransport.h"

MCP45HVX1::MCP45HVX1 pot;

void setup() {
  Serial.begin(115200);
  if (!Wire.begin(8, 9)) {
    Serial.println("I2C setup failed");
    return;
  }

  MCP45HVX1::Config cfg;
  cfg.i2cWrite = transport::wireWrite;
  cfg.i2cWriteRead = transport::wireWriteRead;
  cfg.i2cUser = &Wire;
  cfg.i2cAddress = 0x3C;
  cfg.resolution = MCP45HVX1::Resolution::Bits8;  // MCP45HV51

  const auto status = pot.begin(cfg);
  if (!status.ok()) {
    Serial.printf("begin failed: %s (%ld)\n", status.msg, static_cast<long>(status.detail));
    return;
  }

  const auto settings = pot.getSettings();
  Serial.printf("Wiper=0x%02X TCON=0x%02X\n",
                static_cast<unsigned>(settings.cachedWiper),
                static_cast<unsigned>(settings.cachedTcon));
}

void loop() {}
```

By default `begin()` reads Wiper then TCON and caches both. `getSettings()`
returns that cached state without bus traffic. For fresh register values, call
`readSnapshot()` with a `RegisterSnapshot`. The caller's snapshot changes only
after both reads succeed.

## Using the driver

Every fallible operation returns `Status` with an error code, numeric detail
and a static message. Check `ok()` before using output arguments. For poll
jobs, `inProgress()` means another poll is needed.

| Task | API |
|---|---|
| Set or read the wiper | `writeWiper()`, `readWiper()`, `writeWiperFraction()`, `readWiperFraction()` |
| Step toward an endpoint | `incrementWiper()`, `decrementWiper()` |
| Several commands or readings in one transfer | `sendCommands()`, `readContinuous()` |
| Configure terminal connections | `setTerminalMode()`, `setTerminalEnabled()`, `setSoftwareShutdown()` |
| Inspect register state | `readTerminalStatus()`, `readTcon()`, `readRegister()`, `readLastAddress()` |
| Monitor health | `state()`, `lastError()`, `consecutiveFailures()`, `hardwareStateUncertain()` |
| Handle a restart of the chip | `invalidateDeviceState()`, `recover()`, then write the values again |
| Bound work per call | `startReadSnapshotJob()` or another job starter, then `pollJob()` and `getJobSnapshot()` |

**Transport.** Supply both callbacks even for read-only use. Support
receive-only reads with zero transmitted bytes and reject oversized transfers
before sending any bytes. INC/DEC transactions can contain up to 64 commands.
The default transaction timeout is 50 ms. The optional `nowMs` callback
supplies health timestamps, which otherwise stay at zero. Keep callback
contexts alive for every call that uses them. Serialize access to the driver
and shared bus outside interrupt handlers.

**Startup.** `getConfig()` returns a reference to the instance's current
configuration. Copy it by value to retain a snapshot. Calling
`pot.begin(pot.getConfig())` repeats initialization, including any writes
enabled by `writeInitialWiper` or `writeInitialTcon`. Both default to false.

**Failed transfers.** A write that failed after it may have reached the chip
sets `hardwareStateUncertain()`. The driver never repeats it. Read the register,
write it again or call `recover()` before relying on it. Until then wiper steps
return `STATE_UNKNOWN`. A callback that refuses a transfer before the bus must
return a local code such as `BUSY` or `UNSUPPORTED`. A failed addressed read can leave the selected register
unknown. In that case `readLastAddress()` can return a byte, but cannot update
either cache or verify a pending write.

**Restart of the chip.** If only the chip loses its supply, the wiper goes to
half scale and all terminals are connected, and nothing reports it. One read
that differs from the last known value also sets `hardwareStateUncertain()`.
Call `invalidateDeviceState()` when the application learns of a supply failure
itself. `recover()` reads both registers and writes nothing, so write your
values again, the wiper before the terminals.

**State.** Five failed transfers in a row set `OFFLINE` by default. This is a
label: every call still sends, and the next good read or write of a register
sets `READY`. `recover()` and `startRecoverJob()` set `READY` only after both
registers were read. `probe()`, General Call and `resetI2cState()`, which runs
the optional bus-reset callback, leave the state as it is.

See the [API contract](docs/MCP45HVX1_API_CONTRACT.md) for all status codes,
job budgets, cache rules and limits of the nominal resistance calculations.

## Chip Functions

Sections of DS20005304B and the calls for them. The table at the class in
`MCP45HVX1.h` lists all calls that write. `tools/check_driver_tables.py` compares
both tables with the code.

| Section | Chip function | Calls |
| --- | --- | --- |
| §4.2.1 | Power-on reset: wiper at half scale, TCON FFh, pointer 00h | `begin()` with `requirePowerOnDefaults`, `restorePowerOnDefaults()` and `resetToDefaults()` write the same values |
| §4.2.2 | Brown-out reset under a running host, without a flag | `invalidateDeviceState()`, `recover()`, `startRecoverJob()`, a read that differs from the last known value |
| §4.3.1.1 | SHDN pin | No call: the pin belongs to the board. It overrides TCON and cannot be read over I2C. |
| §4.3.1.2 | TCON: terminals A, W and B and the software shutdown | `writeTcon()`, `readTcon()`, `setTerminalEnabled()`, `startSetTerminalJob()`, `getTerminalEnabled()`, `setTerminalMode()`, `getTerminalMode()`, `setSoftwareShutdown()`, `getSoftwareShutdown()`, `readTerminalStatus()`, `decodeTcon()` |
| §4.3.2 | WLAT pin | No call: the pin belongs to the board. Writes are good while it holds the output. |
| §4.4.1 | Reserved addresses 01h to 03h and 05h to 0Fh | No call: the chip does not acknowledge them, the driver refuses them. |
| §5.1 | Resistance of a code and of a step | `resistanceBToWOhms()`, `resistanceAToWOhms()`, `stepResistanceOhms()`, `nominalResistanceOhms()` |
| §5.3 | Terminal current limit | `maxTerminalCurrentMilliAmps()` |
| §6.2.4 | Four addresses | `begin()` |
| §6.2.6 | High-speed mode | No call: the controller sends the code 00001xxx before the address, so this belongs to the bus driver. |
| §6.2.7 | General Call: write wiper, write TCON, increment, decrement | `generalCallWriteWiper()`, `generalCallWriteTcon()`, `generalCallIncrementWiper()`, `generalCallDecrementWiper()` |
| §6.2.7 | Hardware General Call | No call: it is meant for other parts. Affected silicon takes it as a normal General Call, see the [errata](docs/DEVICE_REFERENCE.md). |
| §7.4.1 | Single write | `writeWiper()`, `writeWiperFraction()`, `writeRegister()`, `startSetWiperJob()` |
| §7.4.2 | Continuous writes | `sendCommands()` |
| §7.5.1 | Read of the last address | `readLastAddress()` |
| §7.5.1.1 | Random read | `readWiper()`, `readWiperFraction()`, `readRegister()`, `readSnapshot()`, `startReadSnapshotJob()` |
| §7.5.2 | Continuous reads | `readContinuous()` |
| §7.6 | Increment, single and continuous, with other commands after it | `incrementWiper()`, `startIncrementWiperJob()`, `sendCommands()` |
| §7.6 | Read command behind other commands in one transfer | No call: a read after the Stop gives the same value, and not every bus driver can read after a long write. |
| §7.7 | Decrement, single and continuous, with other commands after it | `decrementWiper()`, `startDecrementWiperJob()`, `sendCommands()` |
| §8.2 | Software reset of the interface | `resetI2cState()` with the board's `Config::busReset` |

## ESP32 diagnostic examples

`examples/01_basic_bringup_cli` uses Arduino. `examples/espidf_basic` is a
native ESP-IDF application. Both default to GPIO 8/9 at 400 kHz and MCP45HV51.
Check the board wiring and bus speed. For MCP45HV31, select `variant hv31`
or `res 7` and confirm with `state` before issuing writes. The examples
cannot identify the fitted part automatically.

Start with `help`, `cfg`, `state`, `read` or `selftest safe`. Use
`help <command>` or `? <command>` for the safety classification, aliases,
syntax and examples. Help lookup never performs the selected operation.
`color off` disables ANSI output for log capture.

**Direct writes require no arming step.** For example, `mode` reads the
terminal mode, while `mode bw` changes it. Wiper writes, `defaults`,
`raw write` and terminal changes can leave the output changed.
`selftest output` and `stress_mix` attempt to restore and verify the original
registers. Check the restore result and measure the output externally.

Both examples accept these `mode` presets and aliases.

| Preset | Aliases |
|---|---|
| `pot` | `potentiometer` |
| `bw` | `b-w`, `rheostat-bw`, `rheostat_bw` |
| `aw` | `a-w`, `rheostat-aw`, `rheostat_aw` |
| `float` | `wiper-floating`, `floating` |
| `shutdown` | None |

General Call is disabled by default in the library. Both examples enable
the library feature and require `gc arm` before one broadcast command.
Use an isolated bus for General Call tests. Follow the
[hardware procedure](docs/MCP45HVX1_HARDWARE_VALIDATION.md) before
running any output-changing test.

## Building and testing

From a full checkout, run the validator and both documentation checks.
CI uses Python 3.11, PlatformIO Core 6.1.19 and Doxygen 1.15.0.

```bash
python tools/validate.py
doxygen Doxyfile.api
doxygen Doxyfile
```

The validator runs contract, version, artifact and parser checks, host
compiles and CLI tests, native tests and both Arduino builds. Check its
output for skipped tools. For individual PlatformIO steps, use
`pio test -e native`, `pio run -e esp32s3dev` or `pio run -e esp32s2dev`.
On Windows use `.\scripts\pio.cmd` in place of `pio`.

The Arduino example uses pioarduino `55.03.311` (Arduino-ESP32 3.3.11).
CI builds the [native ESP-IDF example](docs/IDF_PORT.md) separately with
ESP-IDF 6.0.1 for ESP32-S2 and ESP32-S3.

## Packaging and documentation

The PlatformIO archive includes both examples, `scripts/generate_version.py`
and its inputs, including `Doxyfile`. The ESP-IDF manifest excludes the
Arduino example, shared Arduino helpers and scripts. Both exclude tests,
tools and reference PDFs. Follow the [release checklist](docs/MCP45HVX1_RELEASE_CHECKLIST.md)
to inspect actual archive contents.

- <a href="docs/README.md">Documentation index</a>
- [Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)
- [MIT license](LICENSE)
