# MCP45HVX1 functional bug audit

2026-12-25 · [`main` at `b75382635f59`](https://github.com/janhavelka/MCP45HVX1/commit/b75382635f59d1b017594d7b73960b9546eb7858)

**2 confirmed functional bugs.**

## Scope and evidence

Framework-neutral core lifecycle, startup ordering, register framing, address-pointer tracking, wiper limits and math, terminal state, General Call, poll jobs, health and recovery, existing fault-injection tests, and CLI diagnostic/readback paths.

Reviewed the public API contract, device reference, implementation and fake I2C behavior. Compiled the unmodified core with g++ in C++17 mode and ran a focused fake-device probe. With an 8-bit wiper at 0x42, a successful Wiper read followed by a timeout after the TCON command was accepted left the driver's known pointer at Wiper. The subsequent receive-only operation returned OK and cached TCON's 0xFF as Wiper. The same probe showed begin(getConfig()) returns INVALID_CONFIG and leaves the previously initialized instance uninitialized. Existing read-failure injection returns before applying the command and misses the first case. No physical hardware was used.

The native Unity test binary passed all 88 tests with none ignored. It was built directly from the driver and test sources with MinGW GCC 15.1 on Windows.

[`src/MCP45HVX1.cpp:42-160`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L42-L160) · [`src/MCP45HVX1.cpp:349-417`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L349-L417) · [`src/MCP45HVX1.cpp:445-495`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L445-L495) · [`src/MCP45HVX1.cpp:640-778`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L640-L778) · [`src/MCP45HVX1.cpp:785-979`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L785-L979) · [`src/MCP45HVX1.cpp:1045-1223`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L1045-L1223) · [`src/MCP45HVX1.cpp:1347-1470`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L1347-L1470) · [`include/MCP45HVX1/CommandTable.h:49-153`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/include/MCP45HVX1/CommandTable.h#L49-L153) · [`include/MCP45HVX1/MCP45HVX1.h:290`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/include/MCP45HVX1/MCP45HVX1.h#L290) · [`docs/DEVICE_REFERENCE.md:117-131`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/docs/DEVICE_REFERENCE.md#L117-L131) · [`test/test_basic.cpp:247-286`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/test/test_basic.cpp#L247-L286) · [`examples/espidf_basic/main/main.cpp:1107-1126`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/examples/espidf_basic/main/main.cpp#L1107-L1126) · [`examples/01_basic_bringup_cli/main.cpp:1659-1673`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/examples/01_basic_bringup_cli/main.cpp#L1659-L1673)

## 1. An uncertain addressed read can cause a later read to update the wrong cache

**Medium severity.** A host model with a changed pointer reproduced a Wiper cache value of `0xFF` while the actual modeled Wiper stayed at `0x42`. The problem requires an intervening pointer change and a later receive-only read.

[`src/MCP45HVX1.cpp:1045-1098`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L1045-L1098) · [`src/MCP45HVX1.cpp:1101-1129`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L1101-L1129) · [`docs/DEVICE_REFERENCE.md:117-131`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/docs/DEVICE_REFERENCE.md#L117-L131) · [`test/test_basic.cpp:247-271`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/test/test_basic.cpp#L247-L271) · [`examples/espidf_basic/main/main.cpp:1107-1126`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/examples/espidf_basic/main/main.cpp#L1107-L1126)

**Reproduction** On MCP45HV51 with Wiper 0x42 and TCON 0xFF, successfully read Wiper, then read TCON and have the transport time out after the register command is acknowledged. Call readLastAddress() while degraded.

**Observed behavior** The device pointer has changed to TCON, but the driver retains its old known Wiper pointer. readLastAddress() returns OK with 0xFF and incorrectly caches that byte as Wiper. The ESP-IDF read diagnostic actually attempts a last-address read following a failed snapshot.

**Recommended fix** Invalidate address-pointer knowledge on any addressed read whose destination cannot be proven. When a transaction or readback is ambiguous, keep the pointer unknown until another validated addressed transfer. Apply the same rule to tracked and raw reads. Keep receive-only data from updating a register cache unless the pointer is known.

**Regression test** Extend the fake transport to change its pointer before returning I2C_TIMEOUT. Verify that readLastAddress() returns the actual byte without changing the wrong cache or clearing register uncertainty. Also test a completed transfer with invalid MSB, and probe() failure.

## 2. Reinitialization using the active configuration erases its own input

**Medium severity.** Passing the getter by reference reproduced a failed reinitialization and an uninitialized instance. A caller-owned copy avoids the alias. The failure is reported before I2C.

[`src/MCP45HVX1.cpp:42-98`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/src/MCP45HVX1.cpp#L42-L98) · [`include/MCP45HVX1/MCP45HVX1.h:151-169`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/include/MCP45HVX1/MCP45HVX1.h#L151-L169) · [`include/MCP45HVX1/MCP45HVX1.h:290`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/include/MCP45HVX1/MCP45HVX1.h#L290) · [`docs/MCP45HVX1_API_CONTRACT.md:183-188`](https://github.com/janhavelka/MCP45HVX1/blob/b75382635f59d1b017594d7b73960b9546eb7858/docs/MCP45HVX1_API_CONTRACT.md#L183-L188)

**Reproduction** Successfully initialize with a valid Config, then call dev.begin(dev.getConfig()) to reinitialize with the same configuration.

**Observed behavior** getConfig() returns a const reference to _config. begin() overwrites _config with defaults before reading the referenced input. It destroys its valid callbacks and returns INVALID_CONFIG, leaving the instance uninitialized even though the supplied configuration was valid.

**Recommended fix** Copy the input configuration into a local value before resetting the instance, then validate and retain that value.

**Regression test** Initialize with valid callbacks and non-default address/resolution, invoke begin(dev.getConfig()), and expect successful baseline reads with those same callbacks and settings.
