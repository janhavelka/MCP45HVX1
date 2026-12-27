# MCP45HVX1 functional bug audit

Originally reviewed on 2026-12-25 at `b75382635f59`. Rechecked on 2026-12-27
at [`93ec952d76d9`](https://github.com/janhavelka/MCP45HVX1/commit/93ec952d76d9a2ace4d69caf83b9c728f0569383).
The driver, examples and tests were unchanged between those revisions.

## Resolution

Both driver findings are fixed in the Unreleased code. The observations
below describe the audited revisions.

1. Raw and tracked reads now share selection and validation rules.
   `test_addressed_timeout_loses_selection_before_or_after_command` covers
   both timeout phases. `test_unknown_last_read_cannot_verify_pending_wiper_write`
   checks that an unidentified byte cannot clear write uncertainty.
2. `begin()` copies its argument before resetting the driver.
   `test_begin_accepts_its_own_config_reference` covers direct reuse, a saved
   reference, a separate copy and invalid input.

## Original findings

| Finding | Verdict at review | What a caller could observe |
| --- | --- | --- |
| 1. Stale address pointer | **Keep, medium** | A later receive-only read can silently update the wrong cache or clear a pending verification. The failure depends on which register the device selected. |
| 2. Aliased configuration | **Keep, low** (was medium) | Reusing the driver's own configuration reference fails explicitly before I2C. A value copy works. |

Both results were reproduced with the unmodified core, MinGW g++ 15.2 in
C++17 mode and a fake bus. The model tracks Wiper, TCON and the last selected
register separately. No hardware was operated. The
[retained audit](RETAINED_BRANCH_AUDIT.md) covers the earlier production
readiness findings and outstanding physical qualification.

## 1. A failed addressed read can leave the wrong register selected in software

**Why this matters.** A receive-only read can return `OK` and mark the wrong
register as verified. This affects the cache and diagnostics. The read itself
does not write either register. A timeout alone cannot establish how far the
bus transaction progressed.

[Microchip DS20005304B §7.5, Figures 7-4 and 7-5, note 3](https://ww1.microchip.com/downloads/aemDocuments/documents/MSLD/ProductDocuments/DataSheets/MCP45HVX1-Data-Sheet-DS20005304.pdf#page=61)
shows the address in the command phase and retention across Stop and repeated
Start. The callback reports one status for the combined transaction. In
[`_readRegisterRaw` and `_readRegisterTracked`](https://github.com/janhavelka/MCP45HVX1/blob/93ec952d76d9a2ace4d69caf83b9c728f0569383/src/MCP45HVX1.cpp#L1045-L1099),
an error or rejected response leaves the prior pointer marked known if it
was known on entry. [`_readLastAddressTracked`](https://github.com/janhavelka/MCP45HVX1/blob/93ec952d76d9a2ace4d69caf83b9c728f0569383/src/MCP45HVX1.cpp#L1101-L1131)
uses that pointer to validate, cache and verify the returned byte.

### Reproduction and controls

Start with Wiper `0x42`, TCON `0xFF`, strict MSB checking and the default
offline threshold of five. Read Wiper successfully. On the next TCON read,
let the fake device select TCON on command `0x4C`, then return `I2C_TIMEOUT`.
For `readLastAddress()`, return the two bytes of the selected register without
a command. Inspect `getSettings()` before and after the last read.

| Case | Observed on the host |
| --- | --- |
| 8-bit, timeout after selection | The device points to TCON and the driver still reports Wiper. The last read returns `OK` and caches `0xFF` as Wiper. The modeled Wiper remains `0x42`. |
| 8-bit, timeout before selection | Both pointers still select Wiper. The last read returns `0x42` and the cache stays correct. |
| 8-bit, completed TCON transfer with MSB `0x01` or invalid TCON `0x0F` | The addressed read returns `REGISTER_MISMATCH`. A subsequent valid receive-only response reproduces the same misattribution. |
| 7-bit, timeout after TCON selection | `0xFF` exceeds the Wiper limit. The last read returns `REGISTER_MISMATCH` and leaves cached Wiper at `0x42`. |
| Start with TCON selected, then time out in `probe()` after selecting Wiper | Health stays `READY`. The last read rejects Wiper `0x42` as malformed TCON. This covers the raw read path. |
| Tracked timeout with `offlineThreshold = 1` | `readLastAddress()` returns `OFFLINE` without another callback. |

**False verification after an ambiguous write.** In a separate 8-bit run,
the fake device applied a Wiper write of `0x43` before returning a timeout.
A successful `probe()` selected Wiper and left its uncertainty pending.
Repeating the late TCON failure and last read exposed the same error.
The driver clears `hardwareStateUncertain()` while caching TCON's `0xFF` as
Wiper. This is a consequence of finding 1. The original write did invalidate
the cache as required by historical H1.

**CLI scope.** With a late TCON timeout during a snapshot, the Arduino
host test of `dump` and bare `raw` made a third callback and cached `0xFF`.
`read` and `rregs` made two callbacks and retained `0x42`. In the ESP-IDF
source, `dump` and bare `raw` call `readRegisters(true)`, which attempts
the last-address read even when the snapshot fails. The `read` and `rregs`
commands pass `false`. See Arduino
`main.cpp:599–640,1487,2168–2174` and ESP-IDF
`main.cpp:1107–1127,1651–1660,1781–1783`. The failed snapshot itself does
not replace the caller's snapshot (`src/MCP45HVX1.cpp:622–633`).

**Fix and regression criteria.** Invalidate pointer knowledge when the
destination of an attempted addressed read is uncertain, including raw
`probe()` reads. Preserve the reported error. While the pointer is unknown,
a valid receive-only frame may return its byte but must leave both caches and
pending verification flags alone. Test that a validated addressed read
restores correct attribution. The existing timeout injections in
`test/test_basic.cpp:247–271` return before applying the command. Add a
failure after selection to cover the missing case.

## 2. Passing the active configuration by reference breaks reinitialization

**Why low severity.** The driver loses its initialized state and reports
`INVALID_CONFIG` before any bus access. The trigger requires the same
instance's configuration reference. No direct use of this pattern was found
in the checked-in examples. Ordinary reinitialization from a separate valid
`Config` works.

[`getConfig()`](https://github.com/janhavelka/MCP45HVX1/blob/93ec952d76d9a2ace4d69caf83b9c728f0569383/include/MCP45HVX1/MCP45HVX1.h#L289-L290)
returns `const Config&` to the stored configuration.
[`begin(const Config&)`](https://github.com/janhavelka/MCP45HVX1/blob/93ec952d76d9a2ace4d69caf83b9c728f0569383/src/MCP45HVX1.cpp#L42-L111)
assigns defaults to that storage before checking the input callbacks. When
both references designate the same object, the check sees null callbacks.

**Reproduction.** Initialize at `0x3F` with 7-bit resolution, valid callbacks
and startup writes disabled. Run each case from a successfully initialized
instance.

| Input to the second call | Observed result |
| --- | --- |
| `dev.begin(dev.getConfig())` | `INVALID_CONFIG`, `UNINIT`, no reads or writes |
| `const auto& saved = dev.getConfig()` followed by `dev.begin(saved)` | Same failure |
| `auto saved = dev.getConfig()` followed by `dev.begin(saved)` | `OK`, two baseline reads at `0x3F`, no writes |

**Fix and regression criteria.** Copy the input before clearing internal
state. Verify the direct and saved-reference calls behave like the value
copy, retaining callbacks, context, address and resolution. Preserve the
existing reset behavior for genuinely invalid configurations.
