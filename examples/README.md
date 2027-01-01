# Examples

| Folder | What it does |
| --- | --- |
| `01_basic_bringup_cli/` | Diagnostic console on Arduino |
| `esp_idf/basic/` | The same console on ESP-IDF |
| `common/` | Sources of the console and the I2C callbacks for both frameworks |
| `common/testkit/` | Shared console and I2C bus, a copy that is never edited here |

SDA is GPIO 8 and SCL is GPIO 9. `common/BoardConfig.h` changes that. Both I2C lines
need pull-ups. SHDN and WLAT are not connected to the ESP32: tie SHDN high and WLAT
low, else the output does not follow the registers.

The examples start with an MCP45HV51 at 0x3C, A0 and A1 at GND. For another chip set
the build defines `MCP45HVX1_I2C_ADDRESS` (0x3C to 0x3F) and `MCP45HVX1_BITS` (7 for an
MCP45HV31, 8 for an MCP45HV51), for example `-DMCP45HVX1_BITS=7`. With PlatformIO they
stand in `build_flags`, for ESP-IDF in the environment variable `EXTRA_CPPFLAGS`. The
chip has no identity, so the console cannot find a wrong part.

## Start the console

```bash
python -m platformio run -e esp32s3dev -t upload -t monitor
idf.py -C examples/esp_idf/basic set-target esp32s3 build flash monitor
```

Both work with ESP32-S3 (USB Serial/JTAG) and ESP32-S2 (USB CDC). Use
`esp32s2dev` or `esp32s2` for the S2.

The start frees the bus and reads the chip. It writes nothing, so wiper and
terminals stay as they were. It does not wait for a terminal, so press Enter if you
see no prompt.

## A first session

```text
> version
> info
> read
> config
> selftest
> stress 1000
```

`help` lists all commands, `help output` one group and `help wiper` one command.
Commands are lower case, numbers are decimal or `0x`. `cancel` stops a command that
runs. The list is also in the [README](../README.md#console-commands).

- `read` and `config` ask the chip. `settings` shows what the driver remembers.
- `addr`, `variant` and `rab` only select. `init` then starts the driver with them.
- `DRIVER_BUSY` is the `BUSY` of the driver. `BUSY` means that another command runs.
- `probe` sees that a device answers, not which one.

## Commands that change the output

What is connected to A, W and B can react to every write. So these commands need
`confirm`:

```text
> wiper mid confirm
> inc 4 confirm
> term a off confirm
> set 100 0xFF confirm
> off
```

- Each of them reads both registers afterwards. `verified=yes` means that the chip
  has the wanted values. It says nothing about the voltage at the terminals.
- `off` opens A, W and B. It never asks, ends a running test and works in every
  state. It does not use the shutdown bit, because that one connects W to B.
- `set` opens the terminals, moves the wiper, reads it back and only then connects.
  Use it to go back to known values.
- `selftest output` and `stress mix` open the terminals first. They connect them
  again only after the chip has shown that the wiper is at its old place. After the
  first error they send no further test value, put the old values back in the order
  of `set` and say `restored=yes`, or `restored=no` if the chip did not show them.
- After a restart of the chip its wiper is in the middle and A, W and B are
  connected. Nothing reports that. `read` shows it.

## General Call

Every device that knows the General Call takes these commands, and some MCP45HVX1
take other values than they were sent (errata DS80000649B). Use them only with an
isolated bus:

```text
> gc wiper 100 confirm
> gc inc confirm
```
