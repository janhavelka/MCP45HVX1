# ESP-IDF Port

The core is framework-neutral. `include/` and `src/` contain no Arduino,
ESP-IDF, FreeRTOS, `Wire`, GPIO, logging or delay code. Applications give all
I2C and time through the callbacks of `Config`.

## Example

`examples/esp_idf/basic` is a diagnostic console, the same source as on
Arduino. It starts in `app_main` and uses the bus and port classes of
`examples/common/testkit/`, which are built on `driver/i2c_master.h`,
`esp_timer`, FreeRTOS delays and the console port of ESP-IDF. It contains no
Arduino code. The commands are in the [README](../README.md#console-commands).

The example does not include a shared-bus mutex or a retry and recovery policy
for other devices on the bus.

The component manifest requires ESP-IDF 5.5.5 or newer. CI builds the example
with 5.5.5 and 6.1, each for the ESP32-S3 and the ESP32-S2. The sources contain
no version switch.

```bash
idf.py -C examples/esp_idf/basic set-target esp32s3 build
```

`tools/check_idf_example_contract.py` keeps Arduino code out of the example and
checks its build files. `tools/check_cli_contract.py` checks that both
frameworks use the same console and bus.

## What The Application Must Provide

1. One owner for the bus and device handles of `driver/i2c_master.h`.
2. A lock around all driver calls and all other users of the bus.
3. `i2cWrite` and `i2cWriteRead` callbacks that keep the given time limit and
   take writes of 64 bytes. `i2cWriteRead` also gets `txLen` 0: only a read.
4. Access to address `0x00` for General Call, if it is allowed.
5. Its own rules for retries, bus recovery, pins, pull-ups and supply rails.

Do not call the driver from an interrupt.

## Error Mapping

The `i2c_master` calls return broad `esp_err_t` values. They do not prove which
byte had no acknowledge. ESP-IDF 6 can give `ESP_ERR_INVALID_RESPONSE` for a
missing acknowledge and for an internal timeout.
`examples/common/Mcp45hvx1Bus.h` maps them so, and keeps the raw code in
`Status::detail`:

| Result of the bus class | Library mapping | Meaning |
| --- | --- | --- |
| Transfer completed | `Err::OK` | |
| `ESP_ERR_TIMEOUT` | `Err::I2C_TIMEOUT` | Also a lock that was not free. Does not prove that the device is absent. |
| Refused before the bus was used | `Err::INVALID_PARAM` | Nothing was sent. |
| No acknowledge of an address-only probe | `Err::I2C_NACK_ADDR` | The only case that proves an absent address. A transfer never gives it. |
| Any other `esp_err_t` | `Err::I2C_ERROR` | A write may have reached the chip. |

An own adapter may use `Err::I2C_NACK_ADDR` and `Err::I2C_NACK_DATA` for a
transfer only if it can tell the phase. `Err::BUSY` means that nothing was
sent, so never return it for a transfer that was started.

After a hardware timeout ESP-IDF itself may free the bus with nine clocks and no
Start before them, also under Arduino. They can end a write that was cut off with
ones, so the wiper can be at another place after a timeout. That is no fault of the
board. The driver counts the register as unproven until it is read or written again.

## What Is Not Proven

CI proves that the example compiles. No recorded hardware run has used the
native ESP-IDF example. Electrical, fault and load tests are in the
[hardware validation guide](MCP45HVX1_HARDWARE_VALIDATION.md).
