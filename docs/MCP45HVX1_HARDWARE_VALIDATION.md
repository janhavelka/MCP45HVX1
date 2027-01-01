# MCP45HVX1 Hardware Validation

This document defines the hardware evidence required before claiming production
readiness, high-voltage validation, analog accuracy, General Call safety, or
field deployment suitability.

Software tests are not a substitute for these checks. Record raw logs and
measurements for every claimed hardware result.

## Evidence Header

Store `result.json` of each run, it has firmware commit, board, part, address,
wiring, load, options, every step and the verdict. Complete this for what it does not
know:

| Field | Value |
|---|---|
| Date/time and operator | Pending |
| Package marking and date code | Pending |
| RAB option | 5 k / 10 k / 50 k / 100 k |
| Datasheet and errata revision reviewed | Pending |
| A1/A0 straps | Pending |
| Measured VL, V+, V− relative to DGND | Pending |
| SHDN wiring | tied / GPIO / external circuit |
| WLAT wiring | tied / GPIO / external circuit |
| Instruments | DMM, scope, logic analyzer, supply, load |
| Safe load used | Pending |
| `run_id` of the runner | Pending |
| General Call isolation confirmation | Pending / not applicable |

## Recorded Safe-Only Evidence

Safe-only runs recorded against the v1.0.0 and v1.1.0 software packages, all with
the runner and the console of that time on an ESP32-S2 fixture driving an MCP45HV51
at `0x3C`:

| Date | Run | Result |
|---|---|---|
| 2026-06-30 | 8-hour soak | `PASS_SAFE_ONLY`; 183,221 soak commands, 0 failures; worst latency `0.188 s` |
| 2026-06-29 | 1-hour soak | `PASS_SAFE_ONLY`; 23,056 soak commands, 0 failures |
| 2026-08-05 | targeted run | `PASS_SAFE_ONLY`; 31 executed checks, 0 failures, final state READY |

Physical qualification remains open. These older safe-only runs do not
qualify the current firmware or complete the output-changing, analog,
high-voltage, SHDN/WLAT, address strap, rail-cycle, fault-injection or
General Call checks below. The present console and test plan have run only
against a model of the chip on a PC.

## Running The Test Plan

`tools/run_mcp45hvx1_hil.py` tests one chip on a board over the console of the
examples. It sends the commands of the console, compares the answers and both
registers, puts the old values back and ends with one verdict. Results lie in
`hil_logs/`, which Git ignores. The runner is not in the packages, so use a full
checkout.

### What to wire

One MCP45HVX1 at SDA GPIO 8 and SCL GPIO 9 with pull-ups, VL from the 3.3 V of the
ESP32, V+ and V− as in the [specified range](DEVICE_REFERENCE.md#electrical-limits),
SHDN at VL and WLAT at DGND. Nobody has to do anything during the run.

With `--allow-load` the wiper goes over its whole range and each terminal is
connected and opened. The wiper only moves while A, W and B are open, and they are
connected only with the wiper at the place that it had before the run. In
`mode shutdown` W is connected to B, whatever TCON had before. So use a load that
takes every combination of connected terminals at this place, and limit the current
of each terminal from outside, for example with 1 kOhm at A and B. **Never run it
with a circuit that must not see an open terminal.** Without `--allow-load` nothing
changes the output.

### The bench file

Copy `docs/hil/bench.example.json` from the repository to a place outside of it, one
file for each chip, and change:

| Field | What to write |
|---|---|
| `board` | The six digits that `version` shows as `board` |
| `label` | Your name for the board, as it is written on it |
| `target` | `esp32s3` or `esp32s2` |
| `dtr` | `true` for the ESP32-S2 with Arduino (USB CDC with TinyUSB), else `false` |
| `part` | Type, package and marking of the chip as you read them. `part_proof` stays `person` |
| `probe` | The address that A1 and A0 select, and `hv31` or `hv51`. For another chip than an MCP45HV51 at 0x3C build the firmware with `MCP45HVX1_I2C_ADDRESS` and `MCP45HVX1_BITS`, see `examples/README.md` |
| `supply_mv`, `wiring` | VL as you measured it, and what you connected, with V+ and V− |
| `other_devices` | Every other device on the bus as `{"addr": "0x3d", "name": "second MCP45HVX1", "general_call_ok": true}` |
| `allowed_classes` | `setting`, `load` for the output, `bus` for General Call and bus recovery |
| `off` | `off` opens A, W and B |
| `load` | What is connected to the terminals, and for how many seconds the chip may drive it |
| `operator` | Your initials |

`general_call_ok` says that this device may take every General Call of the run. Another
MCP45HVX1 then gets another wiper place and other terminals, and nobody puts them
back. The runner refuses the class `bus` if the word is missing at one device. Leave
`bus` out on a shared bus and with silicon that the errata may affect, see the
Errata Review Gate below.

### Run a target

Flash the console from a clean checkout, press reset, close every terminal and run
from this same checkout (`python -m pip install pyserial` is needed for a port):

```text
python tools/run_mcp45hvx1_hil.py --bench <BENCH_FILE> --dry-run --full
python tools/run_mcp45hvx1_hil.py --bench <BENCH_FILE> --port <PORT> --framework arduino
python tools/run_mcp45hvx1_hil.py --bench <BENCH_FILE> --port <PORT> --framework arduino --full
```

The first line opens nothing and lists every command. The second one only reads. The
third one takes all classes that the bench file allows. `--framework esp-idf` is for
the ESP-IDF example, `--help` lists all options.

| Verdict | Exit code | Meaning |
|---|---|---|
| PASS | 0 | Everything that the options allow ran and was good, and both registers are as before |
| FAIL | 1 | Board, chip or library did something wrong, for example a restart or a late answer |
| BLOCKED | 2 | Nothing was tested, for example wrong firmware or a wrong bench file |
| INCONCLUSIVE | 3 | Nobody can tell, for example after Ctrl+C or a lost port |

`result.json` in `hil_logs/<run_id>/` has every step, and in `not_tested` what this
run says nothing about. If a run was killed, `--restore-from <FOLDER>` puts the
registers back. Store the result of the newest full run for each target and framework
as `docs/hil/<run_id>.json`. A PASS does not close the gates below that need an
instrument or a hand.

The last long case repeats cycles that write other values than those after power on and
compare them again, so it finds a restart of the chip alone. `--soak-cycles <N>` or
`--soak-seconds <S>` makes it longer, up to 7 days. The number of cycles is fixed before
the start from the slowest allowed cycle, 60 s, so a fast board ends much earlier.

### On this PC

`python tools/test_mcp45hvx1_plan.py` runs the same plan against the console with a
model of the chip: on good boards, with one fault each that must not pass, with the
other part in the socket, and stopped in the middle. CI runs it too. This is no
hardware evidence.

## Safety Prerequisites

- Review the errata before even a bus scan. Use a dedicated bus for affected
  or unidentified parts. Another client's traffic can be accepted as commands.
- Match the firmware to the physical part. Both examples default to an MCP45HV51 at
  `0x3C`. Neither the driver nor the runner can read which part it is. With the wrong
  one the runner fails, but the wiper has moved by then.
- Validate at the low end of the [specified operating range](DEVICE_REFERENCE.md#electrical-limits)
  before any high-voltage rail or final-load test.
- Use a current-limited supply and a safe load for output-changing tests.
- Verify P0A/P0W/P0B voltage and current limits externally; the driver cannot
  enforce analog rail or terminal-current safety.
- After a manual test put the old values back with `set <wiper> <tcon> confirm`, or
  use `off`. If the result of a run says `not_equal` or `open` for the restore, treat
  the output as uncertain, isolate the load and check the chip by hand.
- Confirm VL, V+, V-, reset, SHDN, and WLAT are stable before calling
  `begin()`.
- Account for `TBORD` = 10 us typical / 20 us maximum after reset exit with
  `VL > VBOR`. The core does not provide rail sequencing or startup delays.

## Address Strap Matrix

Record each populated A1:A0 combination. `scan` shows the address:

| A1 | A0 | Expected 7-bit address | Observed 7-bit address | Pass/fail |
|---:|---:|---:|---|---|
| 0 | 0 | `0x3C` | Pending | Pending |
| 0 | 1 | `0x3D` | Pending | Pending |
| 1 | 0 | `0x3E` | Pending | Pending |
| 1 | 1 | `0x3F` | Pending | Pending |

`0x3C..0x3F` is the only documented range for this part (DS20005304B §6.2.4,
Table 6-2). A device answering at `0x5C..0x5F` is not an MCP45HVX1 — see the
addressing section of [`DEVICE_REFERENCE.md`](DEVICE_REFERENCE.md). The
driver rejects addresses outside `0x3C..0x3F`.

## POR/BOR Rail Cycling

| Check | Expected evidence | Result |
|---|---|---|
| Power-on reset, MCP45HV31 | Wiper reads `0x3F`; TCON reads `0xFF` | Pending |
| Power-on reset, MCP45HV51 | Wiper reads `0x7F`; TCON reads `0xFF` | Pending |
| Brown-out / rail cycling | Readback returns documented volatile defaults after rails recover | Pending |
| Reset exit timing | Measurement or design note shows `TBORD` margin before `begin()` | Pending |
| SHDN/WLAT stable during startup | Pin states logged before first device transaction | Pending |

Restart of the chip alone, by hand: `set 42 0xF8 confirm`, switch VL off and on again,
then `wiper`. It must show the power-on wiper, `status` after it `unproven: yes`, and
`config` both power-on values.

## I2C Fault And Recoverability Checks

Inject faults using safe loads and record raw logs:

| Fault | Expected behavior | Result |
|---|---|---|
| Address NACK during `begin()`/`probe()`, example callbacks | `I2C_ERROR` with the raw code of the framework in `detail` | Pending |
| Address NACK during `begin()`/`probe()`, transport that proves the address phase failed | `DEVICE_NOT_FOUND`, transport detail preserved | Pending |
| Data NACK after write attempt | Original status preserved; affected cache unknown if mutation possible | Pending |
| Timeout after write attempt | Original status preserved; hardware uncertainty set | Pending |
| Bus error after write attempt | Original status preserved; hardware uncertainty set | Pending |
| Device unplug/replug | OFFLINE/DEGRADED label, and a later good read or `recover()` sets READY | Pending |
| Bus reset callback OK | Does not claim READY until a tracked read or `recover()` succeeds | Pending |
| A write that is cut off, then `busrecover` | Nine ones after a Start do not complete the write: both registers keep their values. ESP-IDF itself may send nine clocks without a Start after a hardware timeout, also under Arduino, and they can end the write with ones. So another wiper place after it is no fault of the board | Pending |

Record the injected electrical fault separately from its software status. A transfer
of the example callbacks never gives `I2C_NACK_ADDR`, because the frameworks do not
tell the phase, see the [error mapping](IDF_PORT.md#error-mapping).

## Output-Changing Checks

Run only on a safe load, then repeat on the final circuit only after low-voltage
evidence is accepted. The runner compares the registers, the measurements need a
person:

| Case of the runner or command | Evidence required besides PASS | Result |
|---|---|---|
| `off`: A, W and B open | No current at any terminal | Pending |
| `wiper`, `frac` | Measurement at several codes with `set <wiper> <tcon> confirm` | Pending |
| `steps` | Measured step at two places | Pending |
| `terminals` with `tcon`, `term`, `mode` | Each terminal measured open and connected | Pending |
| `shutdown on`, `mode shutdown` | A open, W at B. Distinguish it from the SHDN pin | Pending |
| `registers`, `selftest` | None | Pending |
| `defaults confirm`, by hand | Wiper in the middle, all terminals connected | Pending |
| Optional startup writes of `Config` | `begin()` evidence showing readback first, write only when enabled, recoverable failure path | Pending |

## Analog Measurement Checks

| Measurement | Required evidence | Result |
|---|---|---|
| P0A/P0W/P0B voltage at endpoints | DMM/scope capture under safe load | Pending |
| P0W movement across codes | Measured low-voltage transfer or resistance behavior | Pending |
| Terminal current | Measured within datasheet limits for selected RAB and rails | Pending |
| Final-circuit loading | Board-level load, leakage, and rail interaction documented | Pending |
| High-voltage operation | Only after low-voltage evidence; required for any high-voltage claim | Pending |

Helper resistance math is idealized. It does not prove tolerance, wiper
resistance, leakage, INL/DNL, temperature behavior, or board-level loading.

## SHDN And WLAT Checks

The runner does not drive these pins. Change them by hand, read the registers with
`read` and record the physical output separately.

| Check | Expected evidence | Result |
|---|---|---|
| SHDN asserted low | Registers read back but physical terminals remain hardware-shutdown overridden | Pending |
| SHDN released high | Physical output follows register/TCON state when external circuitry permits | Pending |
| WLAT high | `wiper <code> confirm` updates the register while the physical wiper is held | Pending |
| WLAT low | Physical output tracks the new Wiper code. Put the old one back. | Pending |
| External override | Readback-vs-physical-output caveat documented for board design | Pending |

## General Call Gate

Use an isolated bus with a single DUT and a safe load. A broadcast can affect every
responder, but the runner restores only the chip of the bench file. Record the
DS80000649B warning and the isolation decision with the run.

The case `general_call` sends all four commands and reads the registers after each.
Each needs `confirm` when it is typed.

| Command | ACK/NACK | Readback verified | Analog measured | Isolation/risk decision |
|---|---|---|---|---|
| `gc wiper <code> confirm` | Pending | Pending | Pending | Pending |
| `gc tcon <value> confirm` | Pending | Pending | Pending | Pending |
| `gc inc confirm` | Pending | Pending | Pending | Pending |
| `gc dec confirm` | Pending | Pending | Pending | Pending |

Shared-bus deployments must not claim General Call safety without logged
evidence and signoff.

## Errata Review Gate

- Record package marking and date code.
- Review `DS80000649B` and any newer Microchip errata before release approval.
- Treat Rev A1 through `1518NNN`, unreadable markings, or unknown silicon as
  affected until proven otherwise.
- For affected or unknown silicon, either isolate MCP45HVX1 on its own I2C bus
  or document explicit shared-bus risk acceptance.

## Evidence Template

Use one entry per check that needs an instrument or a hand:

```text
Check:
Date/time and operator:
Commit:
Fixture and instruments:
Rails and load:
Command/API:
run_id and verdict of the runner:
Logic analyzer capture:
Measurements:
Final readback:
Verdict:
Evidence links:
Reviewer/signoff:
Notes/risk acceptance:
```
