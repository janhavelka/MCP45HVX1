/// @file test_basic.cpp
/// @brief Native contract tests for MCP45HVX1 lifecycle, protocol, and health behavior.

#include <unity.h>

#include <initializer_list>
#include <limits>
#include <type_traits>

#include "MCP45HVX1/MCP45HVX1.h"
#include "FakeMcp45hvx1.h"

#include "Arduino.h"
#include "Wire.h"

TwoWire Wire;

#include "examples/common/I2cTransport.h"

using namespace MCP45HVX1;

namespace {

using Driver = ::MCP45HVX1::MCP45HVX1;

static_assert(static_cast<uint8_t>(Err::STATE_UNKNOWN) == 16, "New error codes are appended");
static_assert(static_cast<uint8_t>(Err::OFFLINE) == 15,
              "Err::OFFLINE must retain its append-only numeric value");

static_assert(!std::is_copy_constructible<Driver>::value,
              "MCP45HVX1 must not be copy constructible");
static_assert(!std::is_copy_assignable<Driver>::value,
              "MCP45HVX1 must not be copy assignable");
static_assert(!std::is_move_constructible<Driver>::value,
              "MCP45HVX1 must not be move constructible");
static_assert(!std::is_move_assignable<Driver>::value,
              "MCP45HVX1 must not be move assignable");

struct FakeBus {
  static constexpr size_t MAX_LOG = 16;

  uint32_t nowMs = 1000;
  uint32_t writeCalls = 0;
  uint32_t readCalls = 0;
  uint32_t generalCallWrites = 0;
  uint32_t resetCalls = 0;
  uint8_t writeLogCount = 0;
  uint8_t readLogCount = 0;
  uint8_t writeAddrLog[MAX_LOG] = {};
  uint8_t writeLenLog[MAX_LOG] = {};
  uint8_t writeByte0Log[MAX_LOG] = {};
  uint8_t writeByte1Log[MAX_LOG] = {};
  uint8_t readAddrLog[MAX_LOG] = {};
  uint8_t readTxLenLog[MAX_LOG] = {};
  uint8_t readRxLenLog[MAX_LOG] = {};
  uint8_t readTxByte0Log[MAX_LOG] = {};

  uint8_t wiper = cmd::WIPER_DEFAULT_8BIT;
  uint8_t tcon = cmd::TCON_DEFAULT;
  uint8_t lastReg = cmd::REG_WIPER0;
  uint8_t readMsb = 0x00;
  Resolution resolution = Resolution::Bits8;

  int readErrorRemaining = 0;
  int writeErrorRemaining = 0;
  int writeErrorAfterMutationRemaining = 0;
  uint8_t writeErrorAfterMutationSkip = 0;
  uint8_t failAfterAppliedCommands = 0;
  uint32_t failReadCall = 0;
  uint32_t failReadAfterCommandCall = 0;
  Status readError = Status::Error(Err::I2C_ERROR, "forced read error", -1);
  Status writeError = Status::Error(Err::I2C_ERROR, "forced write error", -2);
  Status resetStatus = Status::Ok();
};

void logWrite(FakeBus* bus, uint8_t addr, const uint8_t* data, size_t len) {
  if (bus->writeLogCount >= FakeBus::MAX_LOG) {
    return;
  }
  const uint8_t index = bus->writeLogCount++;
  bus->writeAddrLog[index] = addr;
  bus->writeLenLog[index] = static_cast<uint8_t>(len);
  bus->writeByte0Log[index] = (data != nullptr && len > 0) ? data[0] : 0;
  bus->writeByte1Log[index] = (data != nullptr && len > 1) ? data[1] : 0;
}

void logRead(FakeBus* bus, uint8_t addr, const uint8_t* txData, size_t txLen, size_t rxLen) {
  if (bus->readLogCount >= FakeBus::MAX_LOG) {
    return;
  }
  const uint8_t index = bus->readLogCount++;
  bus->readAddrLog[index] = addr;
  bus->readTxLenLog[index] = static_cast<uint8_t>(txLen);
  bus->readRxLenLog[index] = static_cast<uint8_t>(rxLen);
  bus->readTxByte0Log[index] = (txData != nullptr && txLen > 0) ? txData[0] : 0;
}

bool isValidFakeReg(uint8_t reg) {
  return reg == cmd::REG_WIPER0 || reg == cmd::REG_TCON0;
}

uint8_t maxCode(FakeBus* bus) {
  return Driver::maxWiperCode(bus->resolution);
}

uint8_t readFakeReg(FakeBus* bus, uint8_t reg) {
  return reg == cmd::REG_TCON0 ? bus->tcon : bus->wiper;
}

Status applyCommand(FakeBus* bus, uint8_t commandByte, const uint8_t* data,
                    size_t& index, size_t len) {
  const uint8_t reg = static_cast<uint8_t>((commandByte >> 4) & 0x0F);
  const auto op = static_cast<cmd::Command>((commandByte >> 2) & 0x03);

  if (!isValidFakeReg(reg)) {
    return Status::Error(Err::I2C_NACK_DATA, "reserved register", reg);
  }

  bus->lastReg = reg;

  switch (op) {
    case cmd::Command::WriteData:
      if ((index + 1) >= len || data == nullptr) {
        return Status::Error(Err::I2C_NACK_DATA, "missing data byte");
      }
      ++index;
      if (reg == cmd::REG_WIPER0) {
        bus->wiper = data[index] > maxCode(bus) ? maxCode(bus) : data[index];
      } else {
        bus->tcon = Driver::sanitizeTcon(data[index]);
      }
      return Status::Ok();

    case cmd::Command::Increment:
      if (reg != cmd::REG_WIPER0) {
        return Status::Error(Err::I2C_NACK_DATA, "INC invalid for register", reg);
      }
      if (bus->wiper < maxCode(bus)) {
        ++bus->wiper;
      }
      return Status::Ok();

    case cmd::Command::Decrement:
      if (reg != cmd::REG_WIPER0) {
        return Status::Error(Err::I2C_NACK_DATA, "DEC invalid for register", reg);
      }
      if (bus->wiper > 0) {
        --bus->wiper;
      }
      return Status::Ok();

    case cmd::Command::ReadData:
      return Status::Ok();
  }

  return Status::Error(Err::I2C_ERROR, "unknown command");
}

Status applyGeneralCall(FakeBus* bus, const uint8_t* data, size_t len) {
  if (data == nullptr || len == 0) {
    return Status::Error(Err::INVALID_PARAM, "invalid general call");
  }

  switch (data[0]) {
    case cmd::GC_WRITE_WIPER0:
      if (len < 2) {
        return Status::Error(Err::I2C_NACK_DATA, "missing GC wiper data");
      }
      bus->wiper = data[1] > maxCode(bus) ? maxCode(bus) : data[1];
      return Status::Ok();
    case cmd::GC_WRITE_TCON0:
      if (len < 2) {
        return Status::Error(Err::I2C_NACK_DATA, "missing GC TCON data");
      }
      bus->tcon = Driver::sanitizeTcon(data[1]);
      return Status::Ok();
    case cmd::GC_INCREMENT_WIPER0:
      if (bus->wiper < maxCode(bus)) {
        ++bus->wiper;
      }
      return Status::Ok();
    case cmd::GC_DECREMENT_WIPER0:
      if (bus->wiper > 0) {
        --bus->wiper;
      }
      return Status::Ok();
    default:
      return Status::Error(Err::I2C_NACK_DATA, "unknown GC command", data[0]);
  }
}

Status fakeWrite(uint8_t addr, const uint8_t* data, size_t len, uint32_t, void* user) {
  FakeBus* bus = static_cast<FakeBus*>(user);
  bus->writeCalls++;
  if (data == nullptr || len == 0) {
    return Status::Error(Err::INVALID_PARAM, "invalid fake write args");
  }
  if (bus->writeErrorRemaining > 0) {
    bus->writeErrorRemaining--;
    return bus->writeError;
  }
  logWrite(bus, addr, data, len);

  if (addr == cmd::GENERAL_CALL_ADDRESS) {
    bus->generalCallWrites++;
    Status st = applyGeneralCall(bus, data, len);
    if (!st.ok()) {
      return st;
    }
    if (bus->writeErrorAfterMutationRemaining > 0) {
      if (bus->writeErrorAfterMutationSkip > 0) {
        bus->writeErrorAfterMutationSkip--;
        return Status::Ok();
      }
      bus->writeErrorAfterMutationRemaining--;
      return bus->writeError;
    }
    return Status::Ok();
  }

  uint8_t appliedCommands = 0;
  for (size_t i = 0; i < len; ++i) {
    Status st = applyCommand(bus, data[i], data, i, len);
    if (!st.ok()) {
      return st;
    }
    ++appliedCommands;
    if (bus->writeErrorAfterMutationRemaining > 0 &&
        bus->failAfterAppliedCommands > 0 &&
        appliedCommands >= bus->failAfterAppliedCommands) {
      if (bus->writeErrorAfterMutationSkip > 0) {
        bus->writeErrorAfterMutationSkip--;
        continue;
      }
      bus->writeErrorAfterMutationRemaining--;
      return bus->writeError;
    }
  }
  if (bus->writeErrorAfterMutationRemaining > 0) {
    if (bus->writeErrorAfterMutationSkip > 0) {
      bus->writeErrorAfterMutationSkip--;
      return Status::Ok();
    }
    bus->writeErrorAfterMutationRemaining--;
    return bus->writeError;
  }
  return Status::Ok();
}

Status fakeWriteRead(uint8_t addr, const uint8_t* txData, size_t txLen, uint8_t* rxData,
                     size_t rxLen, uint32_t, void* user) {
  FakeBus* bus = static_cast<FakeBus*>(user);
  bus->readCalls++;
  if ((txLen > 0 && txData == nullptr) || rxData == nullptr || rxLen == 0) {
    return Status::Error(Err::INVALID_PARAM, "invalid fake write-read args");
  }
  if (bus->failReadCall != 0U && bus->readCalls == bus->failReadCall) {
    bus->failReadCall = 0;
    return bus->readError;
  }
  if (bus->readErrorRemaining > 0) {
    bus->readErrorRemaining--;
    return bus->readError;
  }
  logRead(bus, addr, txData, txLen, rxLen);

  if (txLen > 0) {
    for (size_t i = 0; i < txLen; ++i) {
      Status st = applyCommand(bus, txData[i], txData, i, txLen);
      if (!st.ok()) {
        return st;
      }
    }
    // The device accepted the address even though the host never got the data.
    if (bus->failReadAfterCommandCall != 0 && bus->readCalls == bus->failReadAfterCommandCall) {
      bus->failReadAfterCommandCall = 0;
      return bus->readError;
    }
  }

  if (!isValidFakeReg(bus->lastReg)) {
    return Status::Error(Err::I2C_NACK_DATA, "invalid last register", bus->lastReg);
  }

  if (rxLen >= 1) {
    rxData[0] = bus->readMsb;
  }
  if (rxLen >= 2) {
    rxData[1] = readFakeReg(bus, bus->lastReg);
  }
  for (size_t i = 2; i < rxLen; ++i) {
    rxData[i] = 0;
  }
  return Status::Ok();
}

uint32_t fakeNowMs(void* user) {
  return static_cast<FakeBus*>(user)->nowMs;
}

Status fakeBusReset(void* user) {
  FakeBus* bus = static_cast<FakeBus*>(user);
  bus->resetCalls++;
  return bus->resetStatus;
}

Config makeConfig(FakeBus& bus) {
  Config cfg;
  cfg.i2cWrite = fakeWrite;
  cfg.i2cWriteRead = fakeWriteRead;
  cfg.i2cUser = &bus;
  cfg.busReset = fakeBusReset;
  cfg.controlUser = &bus;
  cfg.nowMs = fakeNowMs;
  cfg.timeUser = &bus;
  cfg.i2cTimeoutMs = 10;
  cfg.offlineThreshold = 3;
  cfg.i2cAddress = cmd::DEFAULT_ADDRESS;
  cfg.resolution = bus.resolution;
  return cfg;
}

Config makeGeneralCallConfig(FakeBus& bus) {
  Config cfg = makeConfig(bus);
  cfg.allowGeneralCall = true;
  return cfg;
}

Status startTestJob(Driver& dev, JobType type) {
  switch (type) {
    case JobType::SetWiper: return dev.startSetWiperJob(0x44);
    case JobType::ReadSnapshot: return dev.startReadSnapshotJob();
    case JobType::SetTerminal: return dev.startSetTerminalJob(Terminal::A, false);
    case JobType::IncrementWiper: return dev.startIncrementWiperJob(65);
    case JobType::DecrementWiper: return dev.startDecrementWiperJob(65);
    case JobType::Recover: return dev.startRecoverJob();
    default: return Status::Error(Err::INVALID_PARAM, "Invalid test job");
  }
}

}  // namespace

void setUp() {
  Wire = TwoWire{};
}

void tearDown() {}

void test_status_ok_and_error() {
  Status ok = Status::Ok();
  TEST_ASSERT_TRUE(ok.ok());
  Status st = Status::Error(Err::I2C_ERROR, "Test error", 42);
  TEST_ASSERT_FALSE(st.ok());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_INT32(42, st.detail);

  Status pending = Status::InProgress();
  TEST_ASSERT_TRUE(pending.inProgress());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::IN_PROGRESS),
                          static_cast<uint8_t>(pending.code));
}

void test_command_constants() {
  TEST_ASSERT_EQUAL_HEX8(0x3C, cmd::DEFAULT_ADDRESS);
  TEST_ASSERT_EQUAL_HEX8(0x00, cmd::REG_WIPER0);
  TEST_ASSERT_EQUAL_HEX8(0x04, cmd::REG_TCON0);
  TEST_ASSERT_EQUAL_HEX8(0x0C, cmd::makeCommand(cmd::REG_WIPER0, cmd::Command::ReadData));
  TEST_ASSERT_EQUAL_HEX8(0x40, cmd::makeCommand(cmd::REG_TCON0, cmd::Command::WriteData));
  TEST_ASSERT_EQUAL_HEX8(0xF7, cmd::TCON_SHUTDOWN);
}

void test_config_defaults() {
  Config cfg;
  TEST_ASSERT_NULL(cfg.i2cWrite);
  TEST_ASSERT_NULL(cfg.i2cWriteRead);
  TEST_ASSERT_EQUAL_HEX8(cmd::DEFAULT_ADDRESS, cfg.i2cAddress);
  TEST_ASSERT_EQUAL_UINT32(50, cfg.i2cTimeoutMs);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Resolution::Bits8),
                          static_cast<uint8_t>(cfg.resolution));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ResistanceOption::R10K),
                          static_cast<uint8_t>(cfg.resistance));
  TEST_ASSERT_FALSE(cfg.allowGeneralCall);
  TEST_ASSERT_FALSE(cfg.writeInitialWiper);
  TEST_ASSERT_FALSE(cfg.writeInitialTcon);
  TEST_ASSERT_FALSE(cfg.requirePowerOnDefaults);
  TEST_ASSERT_TRUE(cfg.requireReadMsbZero);
  TEST_ASSERT_EQUAL_UINT8(5, cfg.offlineThreshold);
}

void test_begin_rejects_invalid_config() {
  Driver dev;
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);

  Config cfg;
  Status st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_CONFIG), static_cast<uint8_t>(st.code));
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);

  FakeBus bus;
  cfg = makeConfig(bus);
  cfg.i2cTimeoutMs = 0;
  st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_CONFIG), static_cast<uint8_t>(st.code));

  cfg = makeConfig(bus);
  cfg.i2cAddress = 0x60;
  st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_CONFIG), static_cast<uint8_t>(st.code));

  cfg = makeConfig(bus);
  cfg.resistance = static_cast<ResistanceOption>(99);
  st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_CONFIG), static_cast<uint8_t>(st.code));

  cfg = makeConfig(bus);
  cfg.resolution = static_cast<Resolution>(6);
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_CONFIG, dev.begin(cfg).code);
  cfg = makeConfig(bus);
  cfg.resolution = Resolution::Bits7;
  cfg.writeInitialWiper = true;
  cfg.initialWiperCode = 0x80;
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_CONFIG, dev.begin(cfg).code);
  TEST_ASSERT_EQUAL_UINT32(0, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(0, bus.writeCalls);
}

void test_begin_address_matrix() {
  // Validate every byte representable by Config::i2cAddress, including shifted
  // control bytes and the other family's addresses previously accepted here.
  for (uint16_t address = 0; address <= 0xFF; ++address) {
    FakeBus bus;
    Driver dev;
    Config cfg = makeConfig(bus);
    cfg.i2cAddress = static_cast<uint8_t>(address);

    Status st = dev.begin(cfg);
    if (address >= 0x3C && address <= 0x3F) {
      TEST_ASSERT_TRUE(st.ok());
      TEST_ASSERT_TRUE(dev.isInitialized());
      TEST_ASSERT_EQUAL_HEX8(address, dev.getDeviceInfo().i2cAddress);
      TEST_ASSERT_EQUAL_UINT32(2u, bus.readCalls);
    } else {
      TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_CONFIG),
                              static_cast<uint8_t>(st.code));
      TEST_ASSERT_FALSE(dev.isInitialized());
      TEST_ASSERT_EQUAL_UINT32(0u, bus.readCalls);
      TEST_ASSERT_EQUAL_UINT32(0u, bus.writeCalls);
    }
  }
}

void test_begin_reads_and_caches_registers() {
  FakeBus bus;
  bus.wiper = 0x42;
  bus.tcon = 0xFB;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  SettingsSnapshot s;
  TEST_ASSERT_TRUE(dev.getSettings(s).ok());
  TEST_ASSERT_TRUE(s.initialized);
  TEST_ASSERT_TRUE(s.cachedWiperKnown);
  TEST_ASSERT_TRUE(s.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0x42, s.cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(0xFB, s.cachedTcon);
  TEST_ASSERT_EQUAL_UINT32(0u, s.totalSuccess);
  TEST_ASSERT_EQUAL_UINT32(2u, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(0u, bus.writeCalls);
  TEST_ASSERT_EQUAL_UINT8(0u, bus.writeLogCount);

  const SettingsSnapshot byValue = dev.getSettings();
  TEST_ASSERT_EQUAL_HEX8(s.cachedWiper, byValue.cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(s.cachedTcon, byValue.cachedTcon);
}

void test_begin_accepts_its_own_config_reference() {
  FakeBus bus;
  FakeBus control;
  FakeBus clockSource;
  bus.resolution = Resolution::Bits7;
  bus.wiper = 0x42;
  Config cfg = makeConfig(bus);
  cfg.controlUser = &control;
  cfg.timeUser = &clockSource;
  cfg.i2cAddress = 0x3F;
  cfg.i2cTimeoutMs = 37;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  auto checkReinit = [&](uint32_t firstRead) {
    TEST_ASSERT_TRUE(dev.isInitialized());
    TEST_ASSERT_EQUAL_UINT8(DriverState::READY, dev.state());
    const Config& active = dev.getConfig();
    TEST_ASSERT_EQUAL_HEX8(cfg.i2cAddress, active.i2cAddress);
    TEST_ASSERT_EQUAL_UINT8(cfg.resolution, active.resolution);
    TEST_ASSERT_EQUAL_UINT32(cfg.i2cTimeoutMs, active.i2cTimeoutMs);
    TEST_ASSERT_EQUAL_UINT8(cfg.offlineThreshold, active.offlineThreshold);
    TEST_ASSERT_TRUE(active.i2cWrite == cfg.i2cWrite && active.i2cWriteRead == cfg.i2cWriteRead);
    TEST_ASSERT_TRUE(active.busReset == cfg.busReset && active.nowMs == cfg.nowMs);
    TEST_ASSERT_EQUAL_PTR(&bus, active.i2cUser);
    TEST_ASSERT_EQUAL_PTR(&control, active.controlUser);
    TEST_ASSERT_EQUAL_PTR(&clockSource, active.timeUser);
    TEST_ASSERT_EQUAL_UINT32(firstRead + 2, bus.readCalls);
    TEST_ASSERT_EQUAL_UINT32(0, bus.writeCalls);
    TEST_ASSERT_EQUAL_HEX8(0x3F, bus.readAddrLog[firstRead]);
    TEST_ASSERT_EQUAL_HEX8(0x3F, bus.readAddrLog[firstRead + 1]);
    TEST_ASSERT_EQUAL_HEX8(0x0C, bus.readTxByte0Log[firstRead]);
    TEST_ASSERT_EQUAL_HEX8(0x4C, bus.readTxByte0Log[firstRead + 1]);
  };

  const auto copy = dev.getConfig();
  TEST_ASSERT_TRUE(dev.begin(copy).ok());
  checkReinit(2);
  TEST_ASSERT_TRUE(dev.begin(dev.getConfig()).ok());
  checkReinit(4);
  const auto& alias = dev.getConfig();
  TEST_ASSERT_TRUE(dev.begin(alias).ok());
  checkReinit(6);

  cfg.i2cWriteRead = nullptr;
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_CONFIG, dev.begin(cfg).code);
  TEST_ASSERT_EQUAL_UINT8(DriverState::UNINIT, dev.state());
  TEST_ASSERT_FALSE(dev.isInitialized());
  TEST_ASSERT_EQUAL_UINT32(8, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(0, bus.writeCalls);
}

void test_driver_state_alias_matches_state() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::UNINIT),
                          static_cast<uint8_t>(dev.driverState()));

  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(dev.state()),
                          static_cast<uint8_t>(dev.driverState()));

  bus.readErrorRemaining = 1;
  bus.readError = Status::Error(Err::I2C_TIMEOUT, "state alias timeout", -91);
  (void)dev.readWiper(bus.wiper);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(dev.state()),
                          static_cast<uint8_t>(dev.driverState()));
}

void test_get_settings_is_cache_only_and_bus_silent() {
  FakeBus bus;
  bus.wiper = 0x42;
  bus.tcon = 0xFB;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  const uint32_t readsAfterBegin = bus.readCalls;
  const uint32_t writesAfterBegin = bus.writeCalls;

  SettingsSnapshot out;
  TEST_ASSERT_TRUE(dev.getSettings(out).ok());
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(writesAfterBegin, bus.writeCalls);

  const SettingsSnapshot byValue = dev.getSettings();
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(writesAfterBegin, bus.writeCalls);
  TEST_ASSERT_TRUE(byValue.cachedWiperKnown);
  TEST_ASSERT_TRUE(byValue.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0x42, byValue.cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(0xFB, byValue.cachedTcon);
}

void test_read_snapshot_does_not_partially_overwrite_output_on_failure() {
  FakeBus bus;
  bus.wiper = 0x42;
  bus.tcon = 0xFB;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  RegisterSnapshot snapshot{0xAA, 0x55};
  bus.wiper = 0x11;
  bus.tcon = 0xF7;
  bus.failReadCall = bus.readCalls + 2U;
  bus.readError = Status::Error(Err::I2C_BUS, "snapshot TCON read failed", -81);

  Status st = dev.readSnapshot(snapshot);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_INT32(-81, st.detail);
  TEST_ASSERT_EQUAL_HEX8(0xAA, snapshot.wiper);
  TEST_ASSERT_EQUAL_HEX8(0x55, snapshot.tcon);

  SettingsSnapshot settings = dev.getSettings();
  TEST_ASSERT_TRUE(settings.cachedWiperKnown);
  TEST_ASSERT_EQUAL_HEX8(0x11, settings.cachedWiper);
  // The wiper changed without a write, so TCON may have changed too.
  TEST_ASSERT_FALSE(settings.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0xFB, settings.cachedTcon);
  TEST_ASSERT_TRUE(settings.hardwareStateUncertain);
}

void test_begin_preserves_transport_status_except_address_nack() {
  {
    FakeBus bus;
    Driver dev;
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_TIMEOUT, "baseline timeout", -31);
    Status st = dev.begin(makeConfig(bus));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-31, st.detail);
    TEST_ASSERT_FALSE(dev.isInitialized());
  }

  {
    FakeBus bus;
    Driver dev;
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_BUS, "baseline bus error", -32);
    Status st = dev.begin(makeConfig(bus));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-32, st.detail);
  }

  {
    FakeBus bus;
    Driver dev;
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_NACK_DATA, "baseline data NACK", -33);
    Status st = dev.begin(makeConfig(bus));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_DATA),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-33, st.detail);
  }

  {
    FakeBus bus;
    Driver dev;
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_NACK_ADDR, "baseline address NACK", -34);
    Status st = dev.begin(makeConfig(bus));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::DEVICE_NOT_FOUND),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-34, st.detail);
  }
}

void test_begin_without_initial_writes_is_read_only() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.initialized);
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT32(2u, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(0u, bus.writeCalls);
  TEST_ASSERT_EQUAL_UINT8(0u, bus.writeLogCount);
}

void test_device_info_and_resistance_helpers() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.resistance = ResistanceOption::R50K;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  DeviceInfo info = dev.getDeviceInfo();
  TEST_ASSERT_EQUAL_HEX8(cmd::DEFAULT_ADDRESS, info.i2cAddress);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Resolution::Bits8),
                          static_cast<uint8_t>(info.resolution));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ResistanceOption::R50K),
                          static_cast<uint8_t>(info.resistance));
  TEST_ASSERT_EQUAL_UINT32(50000u, info.nominalResistanceOhms);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 196.08f, info.nominalStepOhms);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 6.5f, info.maxTerminalCurrentMilliAmps);

  TEST_ASSERT_EQUAL_UINT32(10000u,
                           Driver::nominalResistanceOhms(ResistanceOption::R10K));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 25.0f,
                           Driver::maxTerminalCurrentMilliAmps(ResistanceOption::R5K));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.5f,
                           Driver::maxTerminalCurrentMilliAmps(ResistanceOption::R10K));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 6.5f,
                           Driver::maxTerminalCurrentMilliAmps(ResistanceOption::R100K));
  TEST_ASSERT_EQUAL_UINT32(100000u,
                           Driver::nominalResistanceOhms(ResistanceOption::R100K));
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 392.16f,
                           Driver::stepResistanceOhms(ResistanceOption::R100K,
                                                         Resolution::Bits8));
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 50196.0f,
                           Driver::resistanceBToWOhms(0x80, ResistanceOption::R100K,
                                                         Resolution::Bits8));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 39.22f,
                           Driver::stepResistanceOhms(ResistanceOption::R10K,
                                                         Resolution::Bits8));
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 5019.6f,
                           Driver::resistanceBToWOhms(0x80, ResistanceOption::R10K,
                                                         Resolution::Bits8));
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 4980.4f,
                           Driver::resistanceAToWOhms(0x80, ResistanceOption::R10K,
                                                         Resolution::Bits8));
}

void test_silicon_errata_info() {
  const SiliconErrataInfo info = Driver::siliconErrataInfo();
  TEST_ASSERT_EQUAL_STRING("DS80000649B", info.documentNumber);
  TEST_ASSERT_EQUAL_STRING("B (July 2015)", info.documentRevision);
  TEST_ASSERT_EQUAL_STRING("MCP45HVX1 Rev. A1 Silicon/Data Sheet Errata",
                           info.documentTitle);
  TEST_ASSERT_TRUE(info.sharedBusI2cHazard);
  TEST_ASSERT_TRUE(info.generalCallAddressDecodeHazard);
  TEST_ASSERT_TRUE(info.hardwareGeneralCallBitIgnored);
  TEST_ASSERT_TRUE(info.uniqueBusWorkaroundForAffectedSilicon);
  TEST_ASSERT_TRUE(info.productionReleaseGateRequired);
  TEST_ASSERT_TRUE(info.sharedBusRiskAcceptanceRequired);
  TEST_ASSERT_TRUE(info.generalCallRequiresIsolatedBusEvidence);
  TEST_ASSERT_TRUE(info.markingSummary != nullptr && info.markingSummary[0] != '\0');
}

void test_device_model_defaults_for_variants_and_registers() {
  TEST_ASSERT_EQUAL_HEX8(0x00, cmd::REG_WIPER0);
  TEST_ASSERT_EQUAL_HEX8(0x04, cmd::REG_TCON0);
  TEST_ASSERT_EQUAL_HEX8(0x3C, cmd::MIN_ADDRESS);
  TEST_ASSERT_EQUAL_HEX8(0x3F, cmd::MAX_ADDRESS);

  TEST_ASSERT_EQUAL_HEX8(0x7F, Driver::maxWiperCode(Resolution::Bits7));
  TEST_ASSERT_EQUAL_HEX8(0xFF, Driver::maxWiperCode(Resolution::Bits8));
  TEST_ASSERT_EQUAL_HEX8(0x3F, Driver::defaultWiperCode(Resolution::Bits7));
  TEST_ASSERT_EQUAL_HEX8(0x7F, Driver::defaultWiperCode(Resolution::Bits8));
  TEST_ASSERT_EQUAL_HEX8(0xFF, cmd::TCON_DEFAULT);
  TEST_ASSERT_EQUAL_HEX8(0xF0, cmd::TCON_RESERVED_MASK);
  TEST_ASSERT_EQUAL_HEX8(0x0F, cmd::TCON_IMPLEMENTED_MASK);

  FakeBus bus7;
  bus7.resolution = Resolution::Bits7;
  bus7.wiper = cmd::WIPER_DEFAULT_7BIT;
  Driver dev7;
  TEST_ASSERT_TRUE(dev7.begin(makeConfig(bus7)).ok());
  DeviceInfo info7 = dev7.getDeviceInfo();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Resolution::Bits7),
                          static_cast<uint8_t>(info7.resolution));
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_MAX_7BIT, info7.maxWiperCode);
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_DEFAULT_7BIT, info7.defaultWiperCode);

  FakeBus bus8;
  Driver dev8;
  TEST_ASSERT_TRUE(dev8.begin(makeConfig(bus8)).ok());
  DeviceInfo info8 = dev8.getDeviceInfo();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Resolution::Bits8),
                          static_cast<uint8_t>(info8.resolution));
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_MAX_8BIT, info8.maxWiperCode);
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_DEFAULT_8BIT, info8.defaultWiperCode);
}

void test_begin_require_power_on_defaults() {
  FakeBus bus;
  bus.wiper = 0x22;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.requirePowerOnDefaults = true;
  Status st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));

  FakeBus bus7;
  bus7.resolution = Resolution::Bits7;
  bus7.wiper = cmd::WIPER_DEFAULT_7BIT + 1u;
  Driver dev7;
  Config cfg7 = makeConfig(bus7);
  cfg7.requirePowerOnDefaults = true;
  st = dev7.begin(cfg7);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));

  FakeBus tconBus;
  tconBus.tcon = 0xF7;
  Driver tconDev;
  Config tconCfg = makeConfig(tconBus);
  tconCfg.requirePowerOnDefaults = true;
  st = tconDev.begin(tconCfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));

  FakeBus ok7;
  ok7.resolution = Resolution::Bits7;
  ok7.wiper = cmd::WIPER_DEFAULT_7BIT;
  Driver ok7Dev;
  Config ok7Cfg = makeConfig(ok7);
  ok7Cfg.requirePowerOnDefaults = true;
  TEST_ASSERT_TRUE(ok7Dev.begin(ok7Cfg).ok());
}

void test_begin_optional_initial_writes() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.writeInitialWiper = true;
  cfg.initialWiperCode = 0x20;
  cfg.writeInitialTcon = true;
  cfg.initialTcon = 0x07;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  TEST_ASSERT_EQUAL_HEX8(0x20, bus.wiper);
  TEST_ASSERT_EQUAL_HEX8(0xF7, bus.tcon);
}

void test_begin_initial_wiper_write_is_explicit_opt_in() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.writeInitialWiper = true;
  cfg.initialWiperCode = 0x20;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  TEST_ASSERT_EQUAL_UINT32(1u, bus.writeCalls);
  TEST_ASSERT_EQUAL_UINT8(1u, bus.writeLogCount);
  TEST_ASSERT_EQUAL_HEX8(cmd::DEFAULT_ADDRESS, bus.writeAddrLog[0]);
  TEST_ASSERT_EQUAL_UINT8(2u, bus.writeLenLog[0]);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_WIPER0, cmd::Command::WriteData),
                         bus.writeByte0Log[0]);
  TEST_ASSERT_EQUAL_HEX8(0x20, bus.writeByte1Log[0]);
  TEST_ASSERT_EQUAL_HEX8(0x20, bus.wiper);
  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_DEFAULT, bus.tcon);
}

void test_begin_initial_tcon_success_then_wiper_mutate_fail_is_recoverable() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.writeInitialTcon = true;
  cfg.initialTcon = 0x07;
  cfg.writeInitialWiper = true;
  cfg.initialWiperCode = 0x20;
  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeErrorAfterMutationSkip = 1;
  bus.writeError = Status::Error(Err::I2C_BUS, "startup wiper failed after mutation", -21);

  Status st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_INT32(-21, st.detail);
  TEST_ASSERT_EQUAL_HEX8(0xF7, bus.tcon);
  TEST_ASSERT_EQUAL_HEX8(0x20, bus.wiper);

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.initialized);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(snap.state));
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0xF7, snap.cachedTcon);
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                          static_cast<uint8_t>(snap.hardwareStateUncertainError.code));
  TEST_ASSERT_EQUAL_UINT8(1u, snap.consecutiveFailures);
  TEST_ASSERT_EQUAL_UINT32(1u, snap.totalFailures);

  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0x20, value);
  snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
}

void test_begin_initial_tcon_mutate_fail_is_recoverable() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.writeInitialTcon = true;
  cfg.initialTcon = 0x07;
  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_TIMEOUT, "startup TCON timeout", -22);

  Status st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0xF7, bus.tcon);

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.initialized);
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(snap.hardwareStateUncertainError.code));
}

void test_begin_initial_write_pre_mutation_failure_does_not_set_uncertainty() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.writeInitialWiper = true;
  cfg.initialWiperCode = 0x20;
  bus.writeErrorRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_NACK_ADDR, "startup address NACK", -23);

  Status st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_ADDR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_DEFAULT_8BIT, bus.wiper);

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.initialized);
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(snap.state));
}

void test_recover_after_failed_startup_write_reads_volatile_state() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.writeInitialWiper = true;
  cfg.initialWiperCode = 0x22;
  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_BUS, "startup write failed after mutation", -24);

  Status st = dev.begin(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
  const uint32_t readsAfterFailedBegin = bus.readCalls;

  TEST_ASSERT_TRUE(dev.recover().ok());
  TEST_ASSERT_EQUAL_UINT32(readsAfterFailedBegin + 2u, bus.readCalls);
  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0x22, snap.cachedWiper);
  TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY),
                          static_cast<uint8_t>(snap.state));
}

void test_failed_begin_clears_stale_runtime_snapshot() {
  FakeBus bus;
  Driver dev;

  Config good = makeConfig(bus);
  good.i2cAddress = 0x3F;
  good.initialWiperCode = 0x20;
  TEST_ASSERT_TRUE(dev.begin(good).ok());
  TEST_ASSERT_TRUE(dev.writeWiper(0x55).ok());

  Config bad = makeConfig(bus);
  bad.i2cWrite = nullptr;
  bad.i2cWriteRead = nullptr;
  Status st = dev.begin(bad);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_CONFIG),
                          static_cast<uint8_t>(st.code));

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.initialized);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::UNINIT),
                          static_cast<uint8_t>(snap.state));
  TEST_ASSERT_EQUAL_HEX8(cmd::DEFAULT_ADDRESS, snap.config.i2cAddress);
  TEST_ASSERT_EQUAL_UINT32(50u, snap.config.i2cTimeoutMs);
  TEST_ASSERT_EQUAL_UINT8(5u, snap.config.offlineThreshold);
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_FALSE(snap.addressPointerKnown);
  TEST_ASSERT_EQUAL_UINT32(0u, snap.totalSuccess);
  TEST_ASSERT_EQUAL_UINT32(0u, snap.totalFailures);
  TEST_ASSERT_EQUAL_UINT8(0u, snap.consecutiveFailures);
}

void test_end_resets_lifecycle_without_device_io() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  TEST_ASSERT_TRUE(dev.writeWiper(0x55).ok());
  const uint32_t readsBeforeEnd = bus.readCalls;
  const uint32_t writesBeforeEnd = bus.writeCalls;

  dev.end();

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.initialized);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::UNINIT),
                          static_cast<uint8_t>(snap.state));
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
  TEST_ASSERT_FALSE(snap.addressPointerKnown);

  uint8_t value = 0;
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.readWiper(value).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.writeRegister(cmd::REG_WIPER0, 0x22).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.generalCallWriteTcon(0xFF).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.recover().code));
  TEST_ASSERT_EQUAL_UINT32(readsBeforeEnd, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(writesBeforeEnd, bus.writeCalls);
}

void test_read_write_wiper() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.writeWiper(0x80).ok());
  TEST_ASSERT_EQUAL_HEX8(0x80, bus.wiper);

  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0x80, value);
  TEST_ASSERT_EQUAL_UINT32(2u, dev.totalSuccess());
}

void test_wire_protocol_frames() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_UINT8(3u, bus.readLogCount);
  TEST_ASSERT_EQUAL_HEX8(cmd::DEFAULT_ADDRESS, bus.readAddrLog[2]);
  TEST_ASSERT_EQUAL_UINT8(1u, bus.readTxLenLog[2]);
  TEST_ASSERT_EQUAL_UINT8(cmd::READ_RESPONSE_LEN, bus.readRxLenLog[2]);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_WIPER0, cmd::Command::ReadData),
                         bus.readTxByte0Log[2]);

  TEST_ASSERT_TRUE(dev.writeWiper(0x33).ok());
  TEST_ASSERT_EQUAL_UINT8(1u, bus.writeLogCount);
  TEST_ASSERT_EQUAL_HEX8(cmd::DEFAULT_ADDRESS, bus.writeAddrLog[0]);
  TEST_ASSERT_EQUAL_UINT8(2u, bus.writeLenLog[0]);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_WIPER0, cmd::Command::WriteData),
                         bus.writeByte0Log[0]);
  TEST_ASSERT_EQUAL_HEX8(0x33, bus.writeByte1Log[0]);

  TEST_ASSERT_TRUE(dev.incrementWiper(70).ok());
  TEST_ASSERT_EQUAL_UINT8(3u, bus.writeLogCount);
  TEST_ASSERT_EQUAL_UINT8(cmd::MAX_COMMAND_CHUNK, bus.writeLenLog[1]);
  TEST_ASSERT_EQUAL_UINT8(6u, bus.writeLenLog[2]);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_WIPER0, cmd::Command::Increment),
                         bus.writeByte0Log[1]);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_WIPER0, cmd::Command::Increment),
                         bus.writeByte0Log[2]);

  TEST_ASSERT_TRUE(dev.readLastAddress(value).ok());
  TEST_ASSERT_EQUAL_UINT8(4u, bus.readLogCount);
  TEST_ASSERT_EQUAL_UINT8(0u, bus.readTxLenLog[3]);
  TEST_ASSERT_EQUAL_UINT8(cmd::READ_RESPONSE_LEN, bus.readRxLenLog[3]);
}

void test_variant_wiper_code_matrix() {
  struct VariantCase {
    Resolution resolution;
    const uint8_t* accepted;
    size_t acceptedCount;
    uint8_t rejected;
    bool hasRejected;
  };

  const uint8_t hv31Accepted[] = {0x00, 0x3F, 0x7F};
  const uint8_t hv51Accepted[] = {0x00, 0x7F, 0x80, 0xFF};
  const VariantCase cases[] = {
      {Resolution::Bits7, hv31Accepted, sizeof(hv31Accepted) / sizeof(hv31Accepted[0]), 0x80,
       true},
      {Resolution::Bits8, hv51Accepted, sizeof(hv51Accepted) / sizeof(hv51Accepted[0]), 0x00,
       false},
  };

  for (const VariantCase& tc : cases) {
    FakeBus bus;
    bus.resolution = tc.resolution;
    bus.wiper = Driver::defaultWiperCode(tc.resolution);
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

    for (size_t i = 0; i < tc.acceptedCount; ++i) {
      const uint8_t code = tc.accepted[i];
      TEST_ASSERT_TRUE(dev.writeWiper(code).ok());
      TEST_ASSERT_EQUAL_HEX8(code, bus.wiper);
      SettingsSnapshot snap = dev.getSettings();
      TEST_ASSERT_TRUE(snap.cachedWiperKnown);
      TEST_ASSERT_EQUAL_HEX8(code, snap.cachedWiper);
      TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
    }

    if (tc.hasRejected) {
      const uint32_t writesBeforeInvalid = bus.writeCalls;
      const uint8_t wiperBeforeInvalid = bus.wiper;
      Status st = dev.writeWiper(tc.rejected);
      TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM),
                              static_cast<uint8_t>(st.code));
      TEST_ASSERT_EQUAL_HEX8(wiperBeforeInvalid, bus.wiper);
      TEST_ASSERT_EQUAL_UINT32(writesBeforeInvalid, bus.writeCalls);
      TEST_ASSERT_TRUE(dev.getSettings().cachedWiperKnown);
      TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
    }
  }
}

void test_increment_decrement_clamp_and_cache() {
  FakeBus bus;
  bus.wiper = 0xFE;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.incrementWiper(3).ok());
  TEST_ASSERT_EQUAL_HEX8(0xFF, bus.wiper);
  TEST_ASSERT_EQUAL_HEX8(0xFF, dev.getSettings().cachedWiper);

  TEST_ASSERT_TRUE(dev.decrementWiper(4).ok());
  TEST_ASSERT_EQUAL_HEX8(0xFB, bus.wiper);
  TEST_ASSERT_EQUAL_HEX8(0xFB, dev.getSettings().cachedWiper);
}

void test_tcon_write_sanitizes_reserved_bits() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_DEFAULT, Driver::sanitizeTcon(cmd::TCON_DEFAULT));
  TEST_ASSERT_EQUAL_HEX8(0xF7, Driver::sanitizeTcon(0x07));

  TEST_ASSERT_TRUE(dev.writeTcon(0x00).ok());
  TEST_ASSERT_EQUAL_UINT8(1u, bus.writeLogCount);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_TCON0, cmd::Command::WriteData),
                         bus.writeByte0Log[0]);
  TEST_ASSERT_EQUAL_HEX8(0xF0, bus.writeByte1Log[0]);
  TEST_ASSERT_EQUAL_HEX8(0xF0, bus.tcon);
  TEST_ASSERT_EQUAL_HEX8(0xF0, dev.getSettings().cachedTcon);

  TerminalStatus decoded = Driver::decodeTcon(cmd::TCON_DEFAULT);
  TEST_ASSERT_FALSE(decoded.softwareShutdown);
  TEST_ASSERT_TRUE(decoded.terminalA);
  TEST_ASSERT_TRUE(decoded.terminalW);
  TEST_ASSERT_TRUE(decoded.terminalB);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TerminalMode::Potentiometer),
                          static_cast<uint8_t>(decoded.mode));
}

void test_terminal_helpers() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.setTerminalEnabled(Terminal::A, false).ok());
  TEST_ASSERT_EQUAL_HEX8(0xFB, bus.tcon);

  bool enabled = true;
  TEST_ASSERT_TRUE(dev.getTerminalEnabled(Terminal::A, enabled).ok());
  TEST_ASSERT_FALSE(enabled);

  TEST_ASSERT_TRUE(dev.setSoftwareShutdown(true).ok());
  TEST_ASSERT_EQUAL_HEX8(0xF3, bus.tcon);

  bool shutdown = false;
  TEST_ASSERT_TRUE(dev.getSoftwareShutdown(shutdown).ok());
  TEST_ASSERT_TRUE(shutdown);

  TEST_ASSERT_TRUE(dev.setTerminalMode(TerminalMode::RheostatAToW).ok());
  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_RHEOSTAT_A_TO_W, bus.tcon);

  TerminalMode mode = TerminalMode::Potentiometer;
  TEST_ASSERT_TRUE(dev.getTerminalMode(mode).ok());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TerminalMode::RheostatAToW),
                          static_cast<uint8_t>(mode));

  TerminalStatus status;
  TEST_ASSERT_TRUE(dev.readTerminalStatus(status).ok());
  TEST_ASSERT_FALSE(status.softwareShutdown);
  TEST_ASSERT_TRUE(status.terminalA);
  TEST_ASSERT_TRUE(status.terminalW);
  TEST_ASSERT_FALSE(status.terminalB);

  status = Driver::decodeTcon(cmd::TCON_SHUTDOWN);
  TEST_ASSERT_TRUE(status.softwareShutdown);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TerminalMode::Shutdown),
                          static_cast<uint8_t>(status.mode));

  TEST_ASSERT_TRUE(dev.writeTcon(0xFA).ok());
  TEST_ASSERT_TRUE(dev.readTerminalStatus(status).ok());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TerminalMode::Custom),
                          static_cast<uint8_t>(status.mode));

  Status st = dev.setTerminalMode(static_cast<TerminalMode>(99));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
  st = dev.setTerminalMode(TerminalMode::Custom);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
}

void test_job_set_wiper_is_one_instruction_and_blocks_interleaving() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  const uint32_t readsAfterBegin = bus.readCalls;

  Status st = dev.startSetWiperJob(0x44);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_TRUE(dev.jobActive());

  uint8_t value = 0;
  st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::BUSY), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin, bus.readCalls);

  st = dev.pollJob(bus.nowMs, 5);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_FALSE(dev.jobActive());
  TEST_ASSERT_EQUAL_UINT32(1u, bus.writeCalls);
  TEST_ASSERT_EQUAL_HEX8(0x44, bus.wiper);

  JobSnapshot job = dev.getJobSnapshot();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(JobType::SetWiper),
                          static_cast<uint8_t>(job.type));
  TEST_ASSERT_FALSE(job.active);
  TEST_ASSERT_TRUE(job.outputChanging);
  TEST_ASSERT_EQUAL_UINT8(1u, job.instructionsPlanned);
  TEST_ASSERT_EQUAL_UINT8(1u, job.instructionsCompleted);
  TEST_ASSERT_EQUAL_UINT8(1u, job.lastPollInstructions);
  TEST_ASSERT_TRUE(job.status.ok());

  SettingsSnapshot settings = dev.getSettings();
  TEST_ASSERT_TRUE(settings.cachedWiperKnown);
  TEST_ASSERT_EQUAL_HEX8(0x44, settings.cachedWiper);
  TEST_ASSERT_FALSE(settings.hardwareStateUncertain);
}

void test_job_snapshot_respects_instruction_budget() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  const uint32_t readsAfterBegin = bus.readCalls;
  bus.wiper = 0x22;
  bus.tcon = 0xF7;

  TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());

  Status st = dev.pollJob(bus.nowMs, 0);
  TEST_ASSERT_TRUE(st.inProgress());
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT8(0u, dev.getJobSnapshot().lastPollInstructions);

  st = dev.pollJob(bus.nowMs, 1);
  TEST_ASSERT_TRUE(st.inProgress());
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin + 1u, bus.readCalls);
  JobSnapshot job = dev.getJobSnapshot();
  TEST_ASSERT_TRUE(job.active);
  TEST_ASSERT_FALSE(job.outputChanging);
  TEST_ASSERT_FALSE(job.registersValid);
  TEST_ASSERT_EQUAL_UINT8(2u, job.instructionsPlanned);
  TEST_ASSERT_EQUAL_UINT8(1u, job.instructionsCompleted);
  TEST_ASSERT_EQUAL_UINT8(1u, job.lastPollInstructions);
  TEST_ASSERT_EQUAL_HEX8(0x22, job.registers.wiper);

  st = dev.pollJob(bus.nowMs, 1);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin + 2u, bus.readCalls);
  job = dev.getJobSnapshot();
  TEST_ASSERT_FALSE(job.active);
  TEST_ASSERT_TRUE(job.registersValid);
  TEST_ASSERT_EQUAL_UINT8(2u, job.instructionsCompleted);
  TEST_ASSERT_EQUAL_HEX8(0x22, job.registers.wiper);
  TEST_ASSERT_EQUAL_HEX8(0xF7, job.registers.tcon);
}

void test_job_terminal_setter_is_visible_read_modify_write() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  const uint32_t readsAfterBegin = bus.readCalls;
  const uint32_t writesAfterBegin = bus.writeCalls;

  TEST_ASSERT_TRUE(dev.startSetTerminalJob(Terminal::A, false).ok());
  Status st = dev.pollJob(bus.nowMs, 1);
  TEST_ASSERT_TRUE(st.inProgress());
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin + 1u, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(writesAfterBegin, bus.writeCalls);
  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_DEFAULT, bus.tcon);

  st = dev.pollJob(bus.nowMs, 1);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_UINT32(writesAfterBegin + 1u, bus.writeCalls);
  TEST_ASSERT_EQUAL_HEX8(0xFB, bus.tcon);

  JobSnapshot job = dev.getJobSnapshot();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(JobType::SetTerminal),
                          static_cast<uint8_t>(job.type));
  TEST_ASSERT_TRUE(job.outputChanging);
  TEST_ASSERT_EQUAL_UINT8(2u, job.instructionsPlanned);
  TEST_ASSERT_EQUAL_UINT8(2u, job.instructionsCompleted);
  TEST_ASSERT_EQUAL_UINT8(1u, job.lastPollInstructions);
}

void test_job_terminal_setter_noop_consumes_read_only() {
  FakeBus bus;
  bus.tcon = 0xFB;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  const uint32_t readsAfterBegin = bus.readCalls;
  const uint32_t writesAfterBegin = bus.writeCalls;

  TEST_ASSERT_TRUE(dev.startSetTerminalJob(Terminal::A, false).ok());
  Status st = dev.pollJob(bus.nowMs, 2);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_UINT32(readsAfterBegin + 1u, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(writesAfterBegin, bus.writeCalls);
  TEST_ASSERT_EQUAL_HEX8(0xFB, bus.tcon);

  JobSnapshot job = dev.getJobSnapshot();
  TEST_ASSERT_EQUAL_UINT8(1u, job.instructionsPlanned);
  TEST_ASSERT_EQUAL_UINT8(1u, job.instructionsCompleted);
  TEST_ASSERT_EQUAL_UINT8(1u, job.lastPollInstructions);
}

void test_job_step_sequence_runs_one_chunk_per_poll() {
  FakeBus bus;
  bus.wiper = 0x00;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  const uint8_t steps = static_cast<uint8_t>(cmd::MAX_COMMAND_CHUNK + 2U);
  TEST_ASSERT_TRUE(dev.startIncrementWiperJob(steps).ok());
  Status st = dev.pollJob(bus.nowMs, 5);
  TEST_ASSERT_TRUE(st.inProgress());
  TEST_ASSERT_EQUAL_UINT32(1u, bus.writeCalls);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(cmd::MAX_COMMAND_CHUNK), bus.writeLenLog[0]);
  TEST_ASSERT_EQUAL_HEX8(static_cast<uint8_t>(cmd::MAX_COMMAND_CHUNK), bus.wiper);

  JobSnapshot job = dev.getJobSnapshot();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(JobType::IncrementWiper),
                          static_cast<uint8_t>(job.type));
  TEST_ASSERT_TRUE(job.outputChanging);
  TEST_ASSERT_EQUAL_UINT8(2u, job.instructionsPlanned);
  TEST_ASSERT_EQUAL_UINT8(1u, job.instructionsCompleted);
  TEST_ASSERT_EQUAL_UINT8(1u, job.lastPollInstructions);

  st = dev.pollJob(bus.nowMs, 5);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_UINT32(2u, bus.writeCalls);
  TEST_ASSERT_EQUAL_UINT8(2u, bus.writeLenLog[1]);
  TEST_ASSERT_EQUAL_HEX8(steps, bus.wiper);
  TEST_ASSERT_EQUAL_UINT8(2u, dev.getJobSnapshot().instructionsCompleted);
}

void test_job_step_failure_stops_remaining_chunks_and_marks_uncertain() {
  FakeBus bus;
  bus.wiper = 0x00;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.startIncrementWiperJob(130).ok());
  Status st = dev.pollJob(bus.nowMs, 5);
  TEST_ASSERT_TRUE(st.inProgress());
  TEST_ASSERT_EQUAL_UINT32(1u, bus.writeCalls);
  TEST_ASSERT_EQUAL_HEX8(static_cast<uint8_t>(cmd::MAX_COMMAND_CHUNK), bus.wiper);

  bus.writeErrorAfterMutationRemaining = 1;
  bus.failAfterAppliedCommands = 1;
  bus.writeError = Status::Error(Err::I2C_TIMEOUT, "timeout after chunk mutation", -130);
  st = dev.pollJob(bus.nowMs, 5);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_INT32(-130, st.detail);
  TEST_ASSERT_FALSE(dev.jobActive());
  TEST_ASSERT_EQUAL_UINT32(2u, bus.writeCalls);
  TEST_ASSERT_EQUAL_HEX8(static_cast<uint8_t>(cmd::MAX_COMMAND_CHUNK + 1U), bus.wiper);

  JobSnapshot job = dev.getJobSnapshot();
  TEST_ASSERT_EQUAL_UINT8(3u, job.instructionsPlanned);
  TEST_ASSERT_EQUAL_UINT8(1u, job.instructionsCompleted);
  TEST_ASSERT_EQUAL_UINT8(1u, job.lastPollInstructions);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(job.status.code));

  SettingsSnapshot settings = dev.getSettings();
  TEST_ASSERT_FALSE(settings.cachedWiperKnown);
  TEST_ASSERT_TRUE(settings.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(settings.hardwareStateUncertainError.code));
}

void test_recover_job_keeps_offline_latch_until_full_readback() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 1;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  Status st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));

  const uint32_t readsAfterOffline = bus.readCalls;
  bus.wiper = 0x33;
  bus.tcon = 0xF7;
  TEST_ASSERT_TRUE(dev.startRecoverJob().ok());

  st = dev.pollJob(bus.nowMs, 1);
  TEST_ASSERT_TRUE(st.inProgress());
  TEST_ASSERT_EQUAL_UINT32(readsAfterOffline + 1u, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));

  st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::BUSY), static_cast<uint8_t>(st.code));

  st = dev.pollJob(bus.nowMs, 1);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_UINT32(readsAfterOffline + 2u, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY),
                          static_cast<uint8_t>(dev.state()));

  JobSnapshot job = dev.getJobSnapshot();
  TEST_ASSERT_TRUE(job.registersValid);
  TEST_ASSERT_EQUAL_HEX8(0x33, job.registers.wiper);
  TEST_ASSERT_EQUAL_HEX8(0xF7, job.registers.tcon);
}

void test_direct_register_access_rejects_reserved() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  uint8_t value = 0;
  Status st = dev.readRegister(0x01, value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));

  st = dev.writeRegister(0x05, 0xAA);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
}

void test_read_last_address() {
  FakeBus bus;
  bus.wiper = 0x55;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.writeTcon(0xFB).ok());
  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readLastAddress(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0xFB, value);

  // A probe selects Wiper but only its tracked readback can verify the write.
  bus.writeErrorAfterMutationRemaining = 1;
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_ERROR, dev.writeWiper(0x43).code);
  TEST_ASSERT_TRUE(dev.probe().ok());
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_TRUE(dev.readLastAddress(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0x43, value);
  TEST_ASSERT_TRUE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_EQUAL_HEX8(0x43, dev.getSettings().cachedWiper);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
}

static void checkUnattributedLastRead(Driver& dev, FakeBus& bus, uint8_t expected) {
  const SettingsSnapshot before = dev.getSettings();
  const uint32_t reads = bus.readCalls;
  const uint8_t index = bus.readLogCount;
  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readLastAddress(value).ok());
  TEST_ASSERT_EQUAL_HEX8(expected, value);
  TEST_ASSERT_EQUAL_UINT32(reads + 1, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT8(index + 1, bus.readLogCount);
  TEST_ASSERT_EQUAL_UINT8(0, bus.readTxLenLog[index]);
  TEST_ASSERT_EQUAL_UINT8(2, bus.readRxLenLog[index]);

  const SettingsSnapshot after = dev.getSettings();
  TEST_ASSERT_EQUAL_HEX8(before.cachedWiper, after.cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(before.cachedTcon, after.cachedTcon);
  TEST_ASSERT_EQUAL(before.cachedWiperKnown, after.cachedWiperKnown);
  TEST_ASSERT_EQUAL(before.cachedTconKnown, after.cachedTconKnown);
  TEST_ASSERT_EQUAL(before.hardwareStateUncertain, after.hardwareStateUncertain);
  TEST_ASSERT_FALSE(before.addressPointerKnown);
  TEST_ASSERT_FALSE(after.addressPointerKnown);
  TEST_ASSERT_EQUAL_UINT32(before.totalSuccess + 1, after.totalSuccess);
  TEST_ASSERT_EQUAL_UINT32(before.totalFailures, after.totalFailures);
}

void test_addressed_timeout_loses_selection_before_or_after_command() {
  for (Resolution resolution : {Resolution::Bits8, Resolution::Bits7}) {
    for (bool late : {true, false}) {
      FakeBus bus;
      bus.wiper = 0x42;
      bus.resolution = resolution;
      Config cfg = makeConfig(bus);
      cfg.offlineThreshold = 5;
      Driver dev;
      TEST_ASSERT_TRUE(dev.begin(cfg).ok());
      uint8_t value = 0;
      TEST_ASSERT_TRUE(dev.readWiper(value).ok());
      TEST_ASSERT_TRUE(dev.getSettings().addressPointerKnown);
      TEST_ASSERT_EQUAL_HEX8(cmd::REG_WIPER0, dev.getSettings().addressPointer);

      bus.readError = Status::Error(Err::I2C_TIMEOUT, "TCON timeout", -41);
      if (late) {
        bus.failReadAfterCommandCall = bus.readCalls + 1;
      } else {
        bus.failReadCall = bus.readCalls + 1;
      }
      const Status st = dev.readTcon(value);
      TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, st.code);
      TEST_ASSERT_EQUAL_INT32(-41, st.detail);
      TEST_ASSERT_EQUAL_HEX8(0x42, value);
      TEST_ASSERT_EQUAL_UINT32(4, bus.readCalls);
      TEST_ASSERT_EQUAL_HEX8(late ? cmd::REG_TCON0 : cmd::REG_WIPER0, bus.lastReg);
      const SettingsSnapshot failed = dev.getSettings();
      TEST_ASSERT_EQUAL_UINT8(DriverState::DEGRADED, failed.state);
      TEST_ASSERT_EQUAL_UINT32(1, failed.totalSuccess);
      TEST_ASSERT_EQUAL_UINT32(1, failed.totalFailures);
      TEST_ASSERT_FALSE(failed.hardwareStateUncertain);
      TEST_ASSERT_TRUE(failed.cachedWiperKnown && failed.cachedTconKnown);
      TEST_ASSERT_EQUAL_HEX8(0x42, failed.cachedWiper);
      TEST_ASSERT_EQUAL_HEX8(0xFF, failed.cachedTcon);
      checkUnattributedLastRead(dev, bus, late ? 0xFF : 0x42);
      TEST_ASSERT_EQUAL_UINT32(0, bus.writeCalls);
    }
  }
}

void test_rejected_addressed_frames_require_valid_reselection() {
  enum class Fault { Msb, Tcon, Wiper };
  for (Fault fault : {Fault::Msb, Fault::Tcon, Fault::Wiper}) {
    FakeBus bus;
    bus.resolution = Resolution::Bits7;
    bus.wiper = 0x42;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());  // TCON selected
    const uint8_t target = fault == Fault::Wiper ? cmd::REG_WIPER0 : cmd::REG_TCON0;
    uint8_t value = 0;
    if (target == cmd::REG_TCON0) {
      TEST_ASSERT_TRUE(dev.readWiper(value).ok());
    }
    if (fault == Fault::Msb) {
      bus.readMsb = 1;
    } else if (fault == Fault::Tcon) {
      bus.tcon = 0x0F;
    } else {
      bus.wiper = 0x80;
    }
    value = 0xAA;
    TEST_ASSERT_EQUAL_UINT8(Err::REGISTER_MISMATCH, dev.readRegister(target, value).code);
    TEST_ASSERT_EQUAL_HEX8(0xAA, value);
    TEST_ASSERT_EQUAL_HEX8(target, bus.lastReg);
    const SettingsSnapshot failed = dev.getSettings();
    TEST_ASSERT_FALSE(failed.addressPointerKnown);
    TEST_ASSERT_FALSE(failed.cachedWiperKnown || failed.cachedTconKnown);
    TEST_ASSERT_EQUAL_HEX8(0x42, failed.cachedWiper);
    TEST_ASSERT_EQUAL_HEX8(0xFF, failed.cachedTcon);

    bus.wiper = 0x43;
    bus.tcon = 0xFB;
    bus.readMsb = 0;
    checkUnattributedLastRead(dev, bus, readFakeReg(&bus, target));

    // Unknown selection skips register validation but still enforces the MSB.
    bus.readMsb = 1;
    TEST_ASSERT_EQUAL_UINT8(Err::REGISTER_MISMATCH, dev.readLastAddress(value).code);
    TEST_ASSERT_EQUAL_HEX8(0xAA, value);
    TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);
    bus.readMsb = 0;
    TEST_ASSERT_TRUE(dev.readRegister(target, value).ok());
    const SettingsSnapshot selected = dev.getSettings();
    TEST_ASSERT_TRUE(selected.addressPointerKnown);
    TEST_ASSERT_EQUAL_HEX8(target, selected.addressPointer);
    TEST_ASSERT_EQUAL(target == cmd::REG_WIPER0, selected.cachedWiperKnown);
    TEST_ASSERT_EQUAL(target == cmd::REG_TCON0, selected.cachedTconKnown);
    TEST_ASSERT_EQUAL_HEX8(target == cmd::REG_WIPER0 ? bus.wiper : 0x42, selected.cachedWiper);
    TEST_ASSERT_EQUAL_HEX8(target == cmd::REG_TCON0 ? bus.tcon : 0xFF, selected.cachedTcon);
  }
}

void test_probe_timeout_loses_selection_without_tracking_health() {
  FakeBus bus;
  bus.wiper = 0x41;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  bus.wiper = 0x42;
  bus.failReadAfterCommandCall = bus.readCalls + 1;
  bus.readError = Status::Error(Err::I2C_TIMEOUT, "probe timeout", -42);
  const Status st = dev.probe();
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, st.code);
  TEST_ASSERT_EQUAL_INT32(-42, st.detail);
  TEST_ASSERT_EQUAL_HEX8(cmd::REG_WIPER0, bus.lastReg);
  const SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_EQUAL_UINT8(DriverState::READY, snap.state);
  TEST_ASSERT_EQUAL_UINT32(0, snap.totalFailures);
  TEST_ASSERT_EQUAL_UINT32(0, snap.totalSuccess);
  TEST_ASSERT_TRUE(snap.lastError.ok());
  TEST_ASSERT_TRUE(snap.cachedWiperKnown && snap.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0x41, snap.cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(0xFF, snap.cachedTcon);
  checkUnattributedLastRead(dev, bus, 0x42);
}

void test_unknown_last_read_cannot_verify_pending_wiper_write() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  bus.writeError = Status::Error(Err::I2C_TIMEOUT, "write timeout", -43);
  bus.writeErrorAfterMutationRemaining = 1;
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, dev.writeWiper(0x43).code);
  TEST_ASSERT_EQUAL_HEX8(0x43, bus.wiper);
  TEST_ASSERT_TRUE(dev.probe().ok());
  TEST_ASSERT_TRUE(dev.getSettings().addressPointerKnown);
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);

  bus.readError = Status::Error(Err::I2C_TIMEOUT, "TCON timeout", -44);
  bus.failReadAfterCommandCall = bus.readCalls + 1;
  uint8_t value = 0;
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, dev.readTcon(value).code);
  checkUnattributedLastRead(dev, bus, 0xFF);
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_TRUE(dev.readTcon(value).ok());
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, dev.hardwareStateUncertainError().code);
  TEST_ASSERT_EQUAL_INT32(-43, dev.hardwareStateUncertainError().detail);
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0x43, value);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
}

void test_address_pointer_guards_preserve_selection_until_transfer() {
  FakeBus bus;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 1;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  uint8_t value = 0;
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_PARAM, dev.readRegister(0x01, value).code);
  TEST_ASSERT_EQUAL_UINT32(2, bus.readCalls);
  TEST_ASSERT_TRUE(dev.getSettings().addressPointerKnown);
  TEST_ASSERT_EQUAL_HEX8(cmd::REG_TCON0, dev.getSettings().addressPointer);

  // The adapter can also reject a request before sending a command.
  bus.failReadCall = bus.readCalls + 1;
  bus.readError = Status::Error(Err::UNSUPPORTED, "local rejection");
  TEST_ASSERT_EQUAL_UINT8(Err::UNSUPPORTED, dev.readWiper(value).code);
  TEST_ASSERT_TRUE(dev.getSettings().addressPointerKnown);
  TEST_ASSERT_EQUAL_HEX8(cmd::REG_TCON0, dev.getSettings().addressPointer);
  TEST_ASSERT_EQUAL_UINT32(0, dev.totalFailures());

  bus.failReadAfterCommandCall = bus.readCalls + 1;
  bus.readError = Status::Error(Err::I2C_TIMEOUT, "offline timeout");
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, dev.readWiper(value).code);
  TEST_ASSERT_EQUAL_UINT8(DriverState::OFFLINE, dev.state());
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);
  TEST_ASSERT_TRUE(dev.readLastAddress(value).ok());
  TEST_ASSERT_EQUAL_UINT32(5, bus.readCalls);
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);
}

void test_snapshot_second_read_timeout_loses_selection() {
  for (bool job : {false, true}) {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    bus.failReadAfterCommandCall = bus.readCalls + 2;
    bus.readError = Status::Error(Err::I2C_TIMEOUT, "snapshot timeout", -45);
    Status st;
    if (job) {
      TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());
      TEST_ASSERT_TRUE(dev.pollJob(0, 1).inProgress());
      TEST_ASSERT_EQUAL_UINT32(3, bus.readCalls);
      st = dev.pollJob(1, 1);
      const JobSnapshot snap = dev.getJobSnapshot();
      TEST_ASSERT_FALSE(snap.active);
      TEST_ASSERT_FALSE(snap.registersValid);
      TEST_ASSERT_EQUAL_UINT8(1, snap.instructionsCompleted);
      TEST_ASSERT_EQUAL_UINT8(1, snap.lastPollInstructions);
    } else {
      RegisterSnapshot snap{0x41, 0xFB};
      st = dev.readSnapshot(snap);
      TEST_ASSERT_EQUAL_HEX8(0x41, snap.wiper);
      TEST_ASSERT_EQUAL_HEX8(0xFB, snap.tcon);
    }
    TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, st.code);
    TEST_ASSERT_EQUAL_INT32(-45, st.detail);
    TEST_ASSERT_EQUAL_UINT32(4, bus.readCalls);
    TEST_ASSERT_EQUAL_HEX8(cmd::REG_TCON0, bus.lastReg);
    checkUnattributedLastRead(dev, bus, 0xFF);
  }
}

void test_i2c_reset_and_restore_defaults() {
  FakeBus bus;
  bus.wiper = 0x11;
  bus.tcon = 0xF3;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.resetI2cState().ok());
  TEST_ASSERT_EQUAL_UINT32(1u, bus.resetCalls);
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);

  TEST_ASSERT_TRUE(dev.restorePowerOnDefaults().ok());
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_DEFAULT_8BIT, bus.wiper);
  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_DEFAULT, bus.tcon);
}

void test_i2c_reset_reports_unsupported_without_callback() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.busReset = nullptr;
  cfg.controlUser = nullptr;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  Status st = dev.resetI2cState();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(0u, bus.resetCalls);
}

void test_general_call_helpers() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeGeneralCallConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.generalCallWriteWiper(0x44).ok());
  TEST_ASSERT_EQUAL_HEX8(0x44, bus.wiper);
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);

  TEST_ASSERT_TRUE(dev.generalCallIncrementWiper().ok());
  TEST_ASSERT_EQUAL_HEX8(0x45, bus.wiper);
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);

  TEST_ASSERT_TRUE(dev.generalCallDecrementWiper().ok());
  TEST_ASSERT_EQUAL_HEX8(0x44, bus.wiper);
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);

  TEST_ASSERT_TRUE(dev.generalCallWriteTcon(0x07).ok());
  TEST_ASSERT_EQUAL_HEX8(0xF7, bus.tcon);
  TEST_ASSERT_FALSE(dev.getSettings().cachedTconKnown);
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);
  TEST_ASSERT_EQUAL_UINT32(4u, bus.generalCallWrites);

  bus.resolution = Resolution::Bits7;
  Driver dev7;
  TEST_ASSERT_TRUE(dev7.begin(makeGeneralCallConfig(bus)).ok());
  Status st = dev7.generalCallWriteWiper(0x80);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
}

void test_general_call_disabled_by_default_without_bus_io() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  const uint32_t writesBefore = bus.writeCalls;
  const uint32_t generalCallsBefore = bus.generalCallWrites;

  Status st = dev.generalCallWriteWiper(0x44);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_STRING("General Call disabled by Config::allowGeneralCall", st.msg);

  st = dev.generalCallWriteTcon(0x07);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(st.code));

  st = dev.generalCallIncrementWiper();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(st.code));

  st = dev.generalCallDecrementWiper();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(st.code));

  TEST_ASSERT_EQUAL_UINT32(writesBefore, bus.writeCalls);
  TEST_ASSERT_EQUAL_UINT32(generalCallsBefore, bus.generalCallWrites);
  TEST_ASSERT_TRUE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_TRUE(dev.getSettings().cachedTconKnown);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
}

void test_i2c_reset_ok_from_degraded_does_not_mark_ready_without_device_read() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  Status st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
  const uint32_t readsBeforeReset = bus.readCalls;

  st = dev.resetI2cState();
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_UINT32(readsBeforeReset, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(1u, bus.resetCalls);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_EQUAL_UINT32(0u, dev.totalSuccess());

  bus.readErrorRemaining = 1;
  st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
}

void test_general_call_success_does_not_prove_local_health_or_stale_pointer() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeGeneralCallConfig(bus)).ok());

  bus.readErrorRemaining = 1;
  bus.readError = Status::Error(Err::I2C_TIMEOUT, "read timeout", -5);
  uint8_t value = 0;
  Status st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT32(0u, dev.totalSuccess());

  TEST_ASSERT_TRUE(dev.generalCallIncrementWiper().ok());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT32(0u, dev.totalSuccess());
  TEST_ASSERT_EQUAL_UINT8(1u, dev.consecutiveFailures());
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);

  TEST_ASSERT_TRUE(dev.writeTcon(0xFB).ok());
  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.addressPointerKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0xFB, snap.cachedTcon);

  TEST_ASSERT_TRUE(dev.generalCallWriteWiper(0x44).ok());
  uint8_t last = 0;
  TEST_ASSERT_TRUE(dev.readLastAddress(last).ok());
  snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.addressPointerKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(0xFB, snap.cachedTcon);
}

void test_i2c_reset_ok_then_device_read_success_returns_ready() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  TEST_ASSERT_FALSE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
  const uint32_t readsBeforeReset = bus.readCalls;

  TEST_ASSERT_TRUE(dev.resetI2cState().ok());
  TEST_ASSERT_EQUAL_UINT32(readsBeforeReset, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));

  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_HEX8(bus.wiper, value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalSuccess());
}

void test_write_wiper_pre_mutation_failure_does_not_set_uncertainty() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.writeErrorRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_NACK_ADDR, "address not acknowledged", -7);
  Status st = dev.writeWiper(0x55);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_ADDR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_DEFAULT_8BIT, bus.wiper);

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
}

void test_write_wiper_mutate_then_fail_marks_uncertain() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_TIMEOUT, "write timed out after mutation", -11);
  Status st = dev.writeWiper(0x55);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x55, bus.wiper);

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(snap.hardwareStateUncertainError.code));
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(dev.hardwareStateUncertainError().code));
}

void test_write_tcon_mutate_then_fail_marks_uncertain() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_NACK_DATA, "data NACK after mutation", -12);
  Status st = dev.writeTcon(0x07);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_DATA),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0xF7, bus.tcon);

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_DATA),
                          static_cast<uint8_t>(snap.hardwareStateUncertainError.code));
}

void test_write_register_mutate_then_fail_marks_target_cache_uncertain() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_TIMEOUT, "raw wiper timeout after mutation", -51);
  Status st = dev.writeRegister(cmd::REG_WIPER0, 0x66);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x66, bus.wiper);
  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);

  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0x66, value);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_NACK_DATA, "raw TCON data NACK after mutation", -52);
  st = dev.writeRegister(cmd::REG_TCON0, 0x07);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_DATA),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0xF7, bus.tcon);
  snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_DATA),
                          static_cast<uint8_t>(snap.hardwareStateUncertainError.code));
}

void test_increment_decrement_partial_failure_marks_uncertain() {
  FakeBus bus;
  bus.wiper = 0x10;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.failAfterAppliedCommands = 1;
  bus.writeError = Status::Error(Err::I2C_TIMEOUT, "timeout after first increment", -13);
  Status st = dev.incrementWiper(3);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x11, bus.wiper);
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());

  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.failAfterAppliedCommands = 1;
  bus.writeError = Status::Error(Err::I2C_ERROR, "failure after first decrement", -14);
  st = dev.decrementWiper(3);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x10, bus.wiper);
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
}

void test_general_call_mutate_then_fail_marks_uncertain() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeGeneralCallConfig(bus)).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_BUS, "general call failed after mutation", -15);
  Status st = dev.generalCallWriteWiper(0x44);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x44, bus.wiper);

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                          static_cast<uint8_t>(snap.hardwareStateUncertainError.code));
}

void test_successful_readback_clears_uncertainty_only_after_all_unknown_verified() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_ERROR, "wiper fail after mutation", -16);
  TEST_ASSERT_FALSE(dev.writeWiper(0x33).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_ERROR, "tcon fail after mutation", -17);
  TEST_ASSERT_FALSE(dev.writeTcon(0x07).ok());

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  checkUnattributedLastRead(dev, bus, bus.tcon);

  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);

  TEST_ASSERT_TRUE(dev.readTcon(value).ok());
  snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_TRUE(snap.cachedTconKnown);
  TEST_ASSERT_FALSE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::OK),
                          static_cast<uint8_t>(snap.hardwareStateUncertainError.code));
}

void test_probe_does_not_update_health_but_recover_does() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  Status st = dev.probe();
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_UINT32(0u, dev.totalSuccess());
  TEST_ASSERT_EQUAL_UINT32(0u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY),
                          static_cast<uint8_t>(dev.state()));

  bus.readErrorRemaining = 1;
  st = dev.probe();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(0u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY),
                          static_cast<uint8_t>(dev.state()));

  bus.readErrorRemaining = 1;
  bus.nowMs = 2000;
  st = dev.recover();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_EQUAL_UINT32(2000u, dev.lastErrorMs());
}

void test_probe_preserves_transport_status_except_address_nack() {
  {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_TIMEOUT, "probe timeout", -41);
    Status st = dev.probe();
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_TIMEOUT),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-41, st.detail);
    TEST_ASSERT_EQUAL_UINT32(0u, dev.totalFailures());
  }

  {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_BUS, "probe bus error", -42);
    Status st = dev.probe();
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-42, st.detail);
    TEST_ASSERT_EQUAL_UINT32(0u, dev.totalFailures());
  }

  {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_NACK_DATA, "probe data NACK", -43);
    Status st = dev.probe();
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_NACK_DATA),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-43, st.detail);
    TEST_ASSERT_EQUAL_UINT32(0u, dev.totalFailures());
  }

  {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(Err::I2C_NACK_ADDR, "probe address NACK", -44);
    Status st = dev.probe();
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::DEVICE_NOT_FOUND),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(-44, st.detail);
    TEST_ASSERT_EQUAL_UINT32(0u, dev.totalFailures());
  }
}

void test_probe_preserves_register_mismatch() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.readMsb = 0x01;
  Status st = dev.probe();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(0u, dev.totalFailures());
}

void test_recover_preserves_transport_status_detail() {
  struct RecoverErrorCase {
    Err injected;
    int32_t detail;
  };

  const RecoverErrorCase cases[] = {
      {Err::I2C_TIMEOUT, -61},
      {Err::I2C_BUS, -62},
      {Err::I2C_NACK_DATA, -63},
      {Err::I2C_NACK_ADDR, -64},
  };

  for (const RecoverErrorCase& tc : cases) {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    bus.readErrorRemaining = 1;
    bus.readError = Status::Error(tc.injected, "recover injected read failure", tc.detail);

    Status st = dev.recover();
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(tc.injected),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_INT32(tc.detail, st.detail);
    TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                            static_cast<uint8_t>(dev.state()));
  }
}

void test_recover_keeps_uncertainty_until_all_unknown_registers_verified() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_TIMEOUT, "wiper timeout after mutation", -71);
  TEST_ASSERT_FALSE(dev.writeWiper(0x33).ok());

  bus.writeErrorAfterMutationRemaining = 1;
  bus.writeError = Status::Error(Err::I2C_NACK_DATA, "tcon data NACK after mutation", -72);
  TEST_ASSERT_FALSE(dev.writeTcon(0x07).ok());

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedWiperKnown);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);

  bus.failReadCall = bus.readCalls + 2U;
  bus.readError = Status::Error(Err::I2C_BUS, "recover TCON read failed", -73);
  Status st = dev.recover();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_INT32(-73, st.detail);

  snap = dev.getSettings();
  TEST_ASSERT_TRUE(snap.cachedWiperKnown);
  TEST_ASSERT_EQUAL_HEX8(0x33, snap.cachedWiper);
  TEST_ASSERT_FALSE(snap.cachedTconKnown);
  TEST_ASSERT_TRUE(snap.hardwareStateUncertain);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(snap.state));

  TEST_ASSERT_TRUE(dev.readTcon(snap.cachedTcon).ok());
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
}

void test_offline_threshold() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 1;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  Status st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));
}

void test_offline_blocks_no_operation() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 1;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  Status st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));

  TEST_ASSERT_TRUE(dev.writeWiper(0x44).ok());
  TEST_ASSERT_EQUAL_HEX8(0x44, bus.wiper);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_TRUE(dev.incrementWiper().ok());
  TEST_ASSERT_TRUE(dev.readLastAddress(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0x45, value);
  TEST_ASSERT_TRUE(dev.restorePowerOnDefaults().ok());
  // The configuration still refuses a General Call.
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(dev.generalCallWriteWiper(0x44).code));
}

void test_recover_is_explicit_path_out_of_offline() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 1;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  TEST_ASSERT_FALSE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));

  const uint32_t readsAfterOffline = bus.readCalls;
  const uint32_t resetsAfterOffline = bus.resetCalls;
  TEST_ASSERT_TRUE(dev.resetI2cState().ok());
  TEST_ASSERT_EQUAL_UINT32(resetsAfterOffline + 1u, bus.resetCalls);
  TEST_ASSERT_EQUAL_UINT32(readsAfterOffline, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));

  TEST_ASSERT_TRUE(dev.recover().ok());
  TEST_ASSERT_EQUAL_UINT32(readsAfterOffline + 2u, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY),
                          static_cast<uint8_t>(dev.state()));

  TEST_ASSERT_TRUE(dev.writeWiper(0x22).ok());
  TEST_ASSERT_EQUAL_HEX8(0x22, bus.wiper);
}

void test_failed_recover_from_offline_reasserts_latch_after_partial_success() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 3;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  bus.readErrorRemaining = cfg.offlineThreshold;
  uint8_t value = 0;
  for (uint8_t i = 0; i < cfg.offlineThreshold; ++i) {
    Status st = dev.readWiper(value);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                            static_cast<uint8_t>(st.code));
  }
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_TRUE(dev.consecutiveFailures() >= cfg.offlineThreshold);

  bus.failReadCall = bus.readCalls + 2U;
  Status st = dev.recover();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));
  TEST_ASSERT_TRUE(dev.consecutiveFailures() >= cfg.offlineThreshold);

  const uint32_t readsAfterRecover = bus.readCalls;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  TEST_ASSERT_EQUAL_UINT32(readsAfterRecover + 1U, bus.readCalls);
}

void test_offline_threshold_zero_normalizes_to_one() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 0;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  TEST_ASSERT_EQUAL_UINT8(1u, dev.getConfig().offlineThreshold);
}

void test_read_msb_mismatch_is_reported() {
  FakeBus bus;
  bus.readMsb = 0x01;
  Driver dev;
  Status st = dev.begin(makeConfig(bus));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));
}

void test_hv31_wiper_readback_exceeding_resolution_is_rejected() {
  {
    FakeBus bus;
    bus.resolution = Resolution::Bits7;
    bus.wiper = 0x80;
    Driver dev;
    Status st = dev.begin(makeConfig(bus));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_FALSE(dev.isInitialized());
  }

  FakeBus bus;
  bus.resolution = Resolution::Bits7;
  bus.wiper = cmd::WIPER_DEFAULT_7BIT;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.wiper = 0x80;
  bus.nowMs = 3100;
  uint8_t value = 0xAA;
  Status st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0xAA, value);
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT32(3100u, dev.lastErrorMs());

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedWiperKnown || snap.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_DEFAULT_7BIT, snap.cachedWiper);
}

void test_tcon_readback_reserved_bits_must_be_high() {
  {
    FakeBus bus;
    bus.tcon = 0x07;
    Driver dev;
    Status st = dev.begin(makeConfig(bus));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_FALSE(dev.isInitialized());
  }

  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.tcon = 0x07;
  bus.nowMs = 3200;
  uint8_t value = 0xAA;
  Status st = dev.readTcon(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0xAA, value);
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT32(3200u, dev.lastErrorMs());

  SettingsSnapshot snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedWiperKnown || snap.cachedTconKnown);
  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_DEFAULT, snap.cachedTcon);

  st = dev.readLastAddress(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(2u, dev.totalFailures());
  snap = dev.getSettings();
  TEST_ASSERT_FALSE(snap.cachedTconKnown || snap.addressPointerKnown);
  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_DEFAULT, snap.cachedTcon);
}

void test_tracked_read_msb_mismatch_updates_health() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.readMsb = 0x01;
  bus.nowMs = 3000;
  uint8_t value = 0;
  Status st = dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::REGISTER_MISMATCH),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT32(3000u, dev.lastErrorMs());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::DEGRADED),
                          static_cast<uint8_t>(dev.state()));
}

void test_require_read_msb_zero_can_be_disabled() {
  FakeBus bus;
  bus.readMsb = 0x01;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.requireReadMsbZero = false;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  uint8_t value = 0;
  TEST_ASSERT_TRUE(dev.readWiper(value).ok());
  bus.failReadAfterCommandCall = bus.readCalls + 1;
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_ERROR, dev.readTcon(value).code);
  checkUnattributedLastRead(dev, bus, bus.tcon);
}

void test_zero_step_commands_are_noops() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  const uint32_t writesBefore = bus.writeCalls;

  TEST_ASSERT_TRUE(dev.incrementWiper(0).ok());
  TEST_ASSERT_TRUE(dev.decrementWiper(0).ok());
  TEST_ASSERT_EQUAL_UINT32(writesBefore, bus.writeCalls);
}

void test_failed_bus_reset_updates_health() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  bus.resetStatus = Status::Error(Err::I2C_BUS, "forced reset fail", -3);
  bus.nowMs = 4000;
  Status st = dev.resetI2cState();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_BUS), static_cast<uint8_t>(st.code));
  TEST_ASSERT_FALSE(dev.getSettings().addressPointerKnown);
  TEST_ASSERT_EQUAL_UINT32(1u, dev.totalFailures());
  TEST_ASSERT_EQUAL_UINT32(4000u, dev.lastErrorMs());
}

void test_conversions() {
  TEST_ASSERT_EQUAL_HEX8(0x80, Driver::codeFromFraction(0.5f, Resolution::Bits8));
  TEST_ASSERT_EQUAL_HEX8(0x40, Driver::codeFromFraction(0.5f, Resolution::Bits7));
  TEST_ASSERT_EQUAL_HEX8(0x00, Driver::codeFromFraction(-0.1f, Resolution::Bits8));
  TEST_ASSERT_EQUAL_HEX8(0xFF, Driver::codeFromFraction(1.1f, Resolution::Bits8));
  TEST_ASSERT_EQUAL_HEX8(0x7F, Driver::codeFromFraction(1.1f, Resolution::Bits7));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, Driver::fractionFromCode(0xFF, Resolution::Bits8));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, Driver::fractionFromCode(0x7F, Resolution::Bits7));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, Driver::fractionFromCode(0xFF, Resolution::Bits7));
}

void test_fraction_endpoint_matrix_by_variant() {
  struct FractionCase {
    Resolution resolution;
    float fraction;
    uint8_t expectedCode;
    float expectedReadback;
  };

  const FractionCase cases[] = {
      {Resolution::Bits7, 0.0f, 0x00, 0.0f},
      {Resolution::Bits7, 0.5f, 0x40, 0.504f},
      {Resolution::Bits7, 1.0f, 0x7F, 1.0f},
      {Resolution::Bits8, 0.0f, 0x00, 0.0f},
      {Resolution::Bits8, 0.5f, 0x80, 0.502f},
      {Resolution::Bits8, 1.0f, 0xFF, 1.0f},
  };

  for (const FractionCase& tc : cases) {
    TEST_ASSERT_EQUAL_HEX8(tc.expectedCode, Driver::codeFromFraction(tc.fraction, tc.resolution));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, tc.expectedReadback,
                             Driver::fractionFromCode(tc.expectedCode, tc.resolution));

    FakeBus bus;
    bus.resolution = tc.resolution;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    TEST_ASSERT_TRUE(dev.writeWiperFraction(tc.fraction).ok());
    TEST_ASSERT_EQUAL_HEX8(tc.expectedCode, bus.wiper);

    float readback = -1.0f;
    TEST_ASSERT_TRUE(dev.readWiperFraction(readback).ok());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, tc.expectedReadback, readback);
  }

  for (const Resolution resolution : {Resolution::Bits7, Resolution::Bits8}) {
    FakeBus bus;
    bus.resolution = resolution;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    const uint32_t writesBeforeInvalid = bus.writeCalls;
    const uint8_t wiperBeforeInvalid = bus.wiper;

    Status st = dev.writeWiperFraction(-0.01f);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM),
                            static_cast<uint8_t>(st.code));
    st = dev.writeWiperFraction(1.01f);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM),
                            static_cast<uint8_t>(st.code));
    st = dev.writeWiperFraction(std::numeric_limits<float>::quiet_NaN());
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM),
                            static_cast<uint8_t>(st.code));
    TEST_ASSERT_EQUAL_UINT32(writesBeforeInvalid, bus.writeCalls);
    TEST_ASSERT_EQUAL_HEX8(wiperBeforeInvalid, bus.wiper);
    TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
  }
}

void test_fraction_read_write_helpers() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  TEST_ASSERT_TRUE(dev.writeWiperFraction(0.5f).ok());
  TEST_ASSERT_EQUAL_HEX8(0x80, bus.wiper);

  float fraction = 0.0f;
  TEST_ASSERT_TRUE(dev.readWiperFraction(fraction).ok());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.502f, fraction);

  const uint32_t writesBeforeInvalid = bus.writeCalls;
  Status st = dev.writeWiperFraction(1.1f);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x80, bus.wiper);
  TEST_ASSERT_EQUAL_UINT32(writesBeforeInvalid, bus.writeCalls);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
  TEST_ASSERT_TRUE(dev.getSettings().cachedWiperKnown);

  st = dev.writeWiperFraction(-0.1f);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x80, bus.wiper);
  TEST_ASSERT_EQUAL_UINT32(writesBeforeInvalid, bus.writeCalls);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
  TEST_ASSERT_TRUE(dev.getSettings().cachedWiperKnown);

  st = dev.writeWiperFraction(std::numeric_limits<float>::quiet_NaN());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_HEX8(0x80, bus.wiper);
  TEST_ASSERT_EQUAL_UINT32(writesBeforeInvalid, bus.writeCalls);
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
  TEST_ASSERT_TRUE(dev.getSettings().cachedWiperKnown);
}

void test_operations_reject_before_begin() {
  Driver dev;
  uint8_t value = 0;
  bool flag = false;
  float fraction = 0.0f;
  TerminalStatus terminalStatus;

  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.readWiper(value).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.writeWiper(0).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.writeTcon(0).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.readWiperFraction(fraction).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.writeWiperFraction(0.0f).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.incrementWiper().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.decrementWiper().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.readTcon(value).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.setTerminalEnabled(Terminal::A, true).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.getSoftwareShutdown(flag).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.readTerminalStatus(terminalStatus).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.readRegister(cmd::REG_WIPER0, value).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.writeRegister(cmd::REG_TCON0, 0xFF).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.readLastAddress(value).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.generalCallWriteWiper(0).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.generalCallWriteTcon(0xFF).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.generalCallIncrementWiper().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.generalCallDecrementWiper().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.resetI2cState().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.restorePowerOnDefaults().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.resetToDefaults().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.recover().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.probe().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.startSetWiperJob(0).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.startReadSnapshotJob().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.startSetTerminalJob(Terminal::A, true).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.startIncrementWiperJob().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.startDecrementWiperJob().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::NOT_INITIALIZED),
                          static_cast<uint8_t>(dev.startRecoverJob().code));
}

void test_restore_defaults_writes_wiper_before_tcon() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  // Start from software shutdown at zero scale: the default TCON reconnects
  // every terminal, so it must be written only after the wiper is restored.
  TEST_ASSERT_TRUE(dev.writeTcon(cmd::TCON_SHUTDOWN).ok());
  TEST_ASSERT_TRUE(dev.writeWiper(0x00).ok());
  bus.writeLogCount = 0;

  TEST_ASSERT_TRUE(dev.restorePowerOnDefaults().ok());
  TEST_ASSERT_EQUAL_UINT8(2u, bus.writeLogCount);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_WIPER0, cmd::Command::WriteData),
                         bus.writeByte0Log[0]);
  TEST_ASSERT_EQUAL_HEX8(cmd::WIPER_DEFAULT_8BIT, bus.writeByte1Log[0]);
  TEST_ASSERT_EQUAL_HEX8(cmd::makeCommand(cmd::REG_TCON0, cmd::Command::WriteData),
                         bus.writeByte0Log[1]);
  TEST_ASSERT_EQUAL_HEX8(cmd::TCON_DEFAULT, bus.writeByte1Log[1]);
}

void test_zero_step_job_does_not_publish_a_stale_snapshot() {
  FakeBus bus;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());

  // Complete a readback job so a populated snapshot exists.
  TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());
  while (dev.jobActive()) {
    (void)dev.pollJob(0, 4);
  }
  TEST_ASSERT_TRUE(dev.getJobSnapshot().registersValid);

  // A zero-step job is a no-op, but it must describe itself rather than leave
  // the previous job's completed readback visible.
  const uint32_t callsBefore = bus.readCalls + bus.writeCalls;
  TEST_ASSERT_TRUE(dev.startIncrementWiperJob(0).ok());
  TEST_ASSERT_TRUE(dev.pollJob(0, 1).ok());
  JobSnapshot snap = dev.getJobSnapshot();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(JobType::IncrementWiper),
                          static_cast<uint8_t>(snap.type));
  TEST_ASSERT_FALSE(snap.active);
  TEST_ASSERT_FALSE(snap.registersValid);
  TEST_ASSERT_EQUAL_UINT8(0u, snap.instructionsPlanned);
  TEST_ASSERT_EQUAL_UINT8(0u, snap.instructionsCompleted);

  TEST_ASSERT_TRUE(dev.startDecrementWiperJob(0).ok());
  TEST_ASSERT_TRUE(dev.pollJob(0, 1).ok());
  snap = dev.getJobSnapshot();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(JobType::DecrementWiper),
                          static_cast<uint8_t>(snap.type));
  TEST_ASSERT_FALSE(snap.registersValid);
  TEST_ASSERT_EQUAL_UINT32(callsBefore, bus.readCalls + bus.writeCalls);
}

void test_general_call_disabled_reports_unsupported_even_when_offline() {
  FakeBus bus;
  Driver dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = 1;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());

  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  (void)dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::OFFLINE),
                          static_cast<uint8_t>(dev.state()));

  // Only the configuration refuses, whatever the state is.
  const uint32_t writesBefore = bus.writeCalls;
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(dev.generalCallWriteWiper(0x10).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(dev.generalCallWriteTcon(0xFF).code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(dev.generalCallIncrementWiper().code));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::UNSUPPORTED),
                          static_cast<uint8_t>(dev.generalCallDecrementWiper().code));
  TEST_ASSERT_EQUAL_UINT32(writesBefore, bus.writeCalls);
}

void test_terminal_mode_and_terminal_bits_round_trip() {
  struct ModeCase {
    TerminalMode mode;
    uint8_t expectedTcon;
  };
  const ModeCase cases[] = {
      {TerminalMode::Potentiometer, cmd::TCON_POTENTIOMETER},
      {TerminalMode::RheostatBToW, cmd::TCON_RHEOSTAT_B_TO_W},
      {TerminalMode::RheostatAToW, cmd::TCON_RHEOSTAT_A_TO_W},
      {TerminalMode::WiperFloating, cmd::TCON_WIPER_FLOATING},
      {TerminalMode::Shutdown, cmd::TCON_SHUTDOWN},
  };

  for (const ModeCase& item : cases) {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    TEST_ASSERT_TRUE(dev.setTerminalMode(item.mode).ok());
    TEST_ASSERT_EQUAL_HEX8(item.expectedTcon, bus.tcon);

    TerminalMode decoded = TerminalMode::Custom;
    TEST_ASSERT_TRUE(dev.getTerminalMode(decoded).ok());
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(item.mode), static_cast<uint8_t>(decoded));
  }

  const Terminal terminals[] = {Terminal::A, Terminal::W, Terminal::B};
  for (const Terminal terminal : terminals) {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    for (int pass = 0; pass < 2; ++pass) {
      const bool enabled = pass != 0;
      TEST_ASSERT_TRUE(dev.setTerminalEnabled(terminal, enabled).ok());
      bool readBack = !enabled;
      TEST_ASSERT_TRUE(dev.getTerminalEnabled(terminal, readBack).ok());
      TEST_ASSERT_EQUAL_INT(enabled ? 1 : 0, readBack ? 1 : 0);
      // Reserved bits must survive every read-modify-write.
      TEST_ASSERT_EQUAL_HEX8(cmd::TCON_RESERVED_MASK, bus.tcon & cmd::TCON_RESERVED_MASK);
    }
  }
}

void test_example_transport_maps_wire_errors_and_read_only_transactions() {
  Wire._clearEndTransmissionResult();
  Wire._clearRequestFromOverride();
  TEST_ASSERT_TRUE(transport::initWire(8, 9, 400000, 77));
  TEST_ASSERT_EQUAL_UINT32(77u, Wire.getTimeOut());

  const uint8_t byte = 0x55;
  Wire._setEndTransmissionResult(2);
  Status st = transport::wireWrite(0x3C, &byte, 1, 123, &Wire);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                          static_cast<uint8_t>(st.code));
  TEST_ASSERT_EQUAL_UINT32(123u, Wire.getTimeOut());

  uint8_t rx[2] = {};
  const uint8_t readData[2] = {0x00, 0x7F};
  Wire._clearEndTransmissionResult();
  Wire._setReadData(readData, sizeof(readData));
  st = transport::wireWriteRead(0x3C, nullptr, 0, rx, sizeof(rx), 124, &Wire);
  TEST_ASSERT_TRUE(st.ok());
  TEST_ASSERT_EQUAL_HEX8(0x7F, rx[1]);
  TEST_ASSERT_EQUAL_UINT32(124u, Wire.getTimeOut());

  Wire._setRequestFromResult(1);
  st = transport::wireWriteRead(0x3C, nullptr, 0, rx, sizeof(rx), 123, &Wire);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR), static_cast<uint8_t>(st.code));
  Wire._clearRequestFromOverride();

  uint8_t tooLargeForStub[65] = {};
  st = transport::wireWrite(0x3C, &byte, 1, 0, &Wire);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
  st = transport::wireWriteRead(0x3C, nullptr, 0, rx, sizeof(rx), 0, &Wire);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
  st = transport::wireWrite(0x3C, tooLargeForStub, sizeof(tooLargeForStub), 123, &Wire);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));
  st = transport::wireWriteRead(0x3C, tooLargeForStub, sizeof(tooLargeForStub),
                                rx, sizeof(rx), 123, &Wire);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::INVALID_PARAM), static_cast<uint8_t>(st.code));

  // A full MAX_COMMAND_CHUNK INC/DEC burst is what the core actually emits, so
  // the transport must accept exactly that size, not just reject one more.
  uint8_t fullChunk[cmd::MAX_COMMAND_CHUNK] = {};
  Wire._clearEndTransmissionResult();
  st = transport::wireWrite(0x3C, fullChunk, sizeof(fullChunk), 123, &Wire);
  TEST_ASSERT_TRUE(st.ok());

  // ESP32 Wire returns zero for several failures, including timeout; the
  // adapter cannot infer an address NACK from the byte count alone.
  Wire._setRequestFromResult(0);
  st = transport::wireWriteRead(0x3C, nullptr, 0, rx, sizeof(rx), 123, &Wire);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Err::I2C_ERROR),
                          static_cast<uint8_t>(st.code));
  Wire._clearRequestFromOverride();
}

void test_startup_orders_from_current_and_requested_connections() {
  struct Case { uint8_t current; uint8_t target; bool tconFirst; };
  const Case cases[] = {
      {0xF8, 0xFF, false}, {0xF7, 0xFF, false},
      {0xF8, 0xFB, false}, {0xFD, 0xFB, false}, {0xF7, 0xFB, false},
      {0xFB, 0xFE, false}, {0xFF, 0xFB, true}, {0xFF, 0xFD, true},
      {0xFF, 0xF7, true}, {0xF8, 0xF7, true}, {0xFB, 0xFB, true},
  };
  for (const Case& tc : cases) {
    for (uint8_t failurePhase = 0; failurePhase < 3; ++failurePhase) {
      FakeBus bus;
      bus.wiper = 0x11;
      bus.tcon = tc.current;
      Config cfg = makeConfig(bus);
      cfg.writeInitialWiper = true;
      cfg.initialWiperCode = 0x66;
      cfg.writeInitialTcon = true;
      cfg.initialTcon = tc.target;
      // 0 and 1 fail after mutation on that write; 2 means full success.
      if (failurePhase < 2) {
        bus.writeErrorAfterMutationRemaining = 1;
        bus.writeErrorAfterMutationSkip = failurePhase;
        bus.writeError = Status::Error(Err::I2C_TIMEOUT, "startup mutation", -53);
      }
      Driver dev;
      const Status st = dev.begin(cfg);
      TEST_ASSERT_EQUAL_UINT8(failurePhase < 2 ? Err::I2C_TIMEOUT : Err::OK, st.code);
      const uint8_t writes = failurePhase == 0 ? 1 : 2;
      TEST_ASSERT_EQUAL_UINT32(writes, bus.writeCalls);
      TEST_ASSERT_EQUAL_HEX8(tc.tconFirst ? 0x40 : 0x00, bus.writeByte0Log[0]);
      if (writes == 2) {
        TEST_ASSERT_EQUAL_HEX8(tc.tconFirst ? 0x00 : 0x40, bus.writeByte0Log[1]);
      }
      TEST_ASSERT_TRUE(dev.isInitialized());
      const SettingsSnapshot settings = dev.getSettings();
      TEST_ASSERT_EQUAL(failurePhase < 2, settings.hardwareStateUncertain);
      if (failurePhase < 2) {
        const bool failedTcon = (failurePhase == 0) == tc.tconFirst;
        TEST_ASSERT_EQUAL(!failedTcon, settings.cachedTconKnown);
        TEST_ASSERT_EQUAL(failedTcon, settings.cachedWiperKnown);
        TEST_ASSERT_EQUAL_INT32(-53, settings.hardwareStateUncertainError.detail);
      }
      TEST_ASSERT_EQUAL_HEX8((writes == 2 || !tc.tconFirst) ? 0x66 : 0x11, bus.wiper);
      TEST_ASSERT_EQUAL_HEX8((writes == 2 || tc.tconFirst) ? tc.target : tc.current, bus.tcon);
    }
  }
}

void test_failed_begin_baseline_paths_clear_runtime_state() {
  for (uint8_t failure = 0; failure < 4; ++failure) {
    FakeBus bus;
    Driver dev;
    Config cfg = makeConfig(bus);
    TEST_ASSERT_TRUE(dev.begin(cfg).ok());
    TEST_ASSERT_TRUE(dev.writeWiper(0x55).ok());
    TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());
    cfg.requirePowerOnDefaults = failure >= 2;
    cfg.i2cAddress = 0x3F;
    if (failure < 2) {
      bus.failReadCall = bus.readCalls + failure + 1U;
    } else if (failure == 3) {
      bus.wiper = cmd::WIPER_DEFAULT_8BIT;
      bus.tcon = 0xFB;
    }
    const uint32_t writesBefore = bus.writeCalls;
    const Status st = dev.begin(cfg);
    TEST_ASSERT_EQUAL_UINT8(failure < 2 ? Err::I2C_ERROR : Err::REGISTER_MISMATCH, st.code);
    const SettingsSnapshot s = dev.getSettings();
    TEST_ASSERT_FALSE(s.initialized);
    TEST_ASSERT_EQUAL_UINT8(DriverState::UNINIT, s.state);
    TEST_ASSERT_NULL(s.config.i2cWrite);
    TEST_ASSERT_NULL(s.config.i2cWriteRead);
    TEST_ASSERT_NULL(s.config.i2cUser);
    TEST_ASSERT_EQUAL_HEX8(cmd::DEFAULT_ADDRESS, s.config.i2cAddress);
    TEST_ASSERT_FALSE(s.cachedWiperKnown);
    TEST_ASSERT_FALSE(s.cachedTconKnown);
    TEST_ASSERT_FALSE(s.addressPointerKnown);
    TEST_ASSERT_FALSE(s.hardwareStateUncertain);
    TEST_ASSERT_EQUAL_UINT32(0, s.totalSuccess);
    TEST_ASSERT_EQUAL_UINT32(0, s.totalFailures);
    TEST_ASSERT_EQUAL_UINT8(0, s.consecutiveFailures);
    TEST_ASSERT_EQUAL_UINT32(0, s.lastOkMs);
    TEST_ASSERT_EQUAL_UINT32(0, s.lastErrorMs);
    TEST_ASSERT_TRUE(s.lastError.ok());
    TEST_ASSERT_EQUAL_UINT8(JobType::None, dev.getJobSnapshot().type);
    TEST_ASSERT_FALSE(dev.jobActive());
    TEST_ASSERT_EQUAL_UINT32(writesBefore, bus.writeCalls);
  }
}

void test_poll_without_a_started_job_is_invalid() {
  Driver dev;
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_PARAM, dev.pollJob(0, 1).code);
  FakeBus bus;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_PARAM, dev.pollJob(0, 1).code);
  TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());
  TEST_ASSERT_TRUE(dev.pollJob(0, 2).ok());
  TEST_ASSERT_TRUE(dev.pollJob(0, 2).ok());
  TEST_ASSERT_EQUAL_UINT32(4, bus.readCalls);
  dev.end();
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_PARAM, dev.pollJob(0, 1).code);
}

void test_job_busy_offline_and_end_guards_are_bus_silent() {
  const JobType types[] = {JobType::SetWiper, JobType::ReadSnapshot, JobType::SetTerminal,
                          JobType::IncrementWiper, JobType::DecrementWiper, JobType::Recover};
  FakeBus bus;
  Driver dev;
  Config cfg = makeGeneralCallConfig(bus);
  cfg.offlineThreshold = 1;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());
  for (JobType type : types) {
    TEST_ASSERT_EQUAL_UINT8(Err::BUSY, startTestJob(dev, type).code);
    TEST_ASSERT_EQUAL_UINT8(JobType::ReadSnapshot, dev.getJobSnapshot().type);
  }
  TEST_ASSERT_EQUAL_UINT8(Err::BUSY, dev.probe().code);
  TEST_ASSERT_EQUAL_UINT8(Err::BUSY, dev.generalCallWriteWiper(0x44).code);
  TEST_ASSERT_EQUAL_UINT8(Err::BUSY, dev.generalCallWriteTcon(0xFF).code);
  TEST_ASSERT_EQUAL_UINT8(Err::BUSY, dev.generalCallIncrementWiper().code);
  TEST_ASSERT_EQUAL_UINT8(Err::BUSY, dev.generalCallDecrementWiper().code);
  dev.end();
  TEST_ASSERT_FALSE(dev.jobActive());
  TEST_ASSERT_EQUAL_UINT8(JobType::None, dev.getJobSnapshot().type);
  TEST_ASSERT_EQUAL_UINT32(2, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(0, bus.writeCalls);

  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  bus.readErrorRemaining = 1;
  uint8_t value = 0;
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_ERROR, dev.readWiper(value).code);
  TEST_ASSERT_EQUAL_UINT8(DriverState::OFFLINE, dev.state());
  TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
  TEST_ASSERT_EQUAL_UINT32(5, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(0, bus.writeCalls);
  TEST_ASSERT_TRUE(dev.startRecoverJob().ok());
  TEST_ASSERT_TRUE(dev.pollJob(0, 2).ok());
  TEST_ASSERT_EQUAL_UINT8(DriverState::READY, dev.state());
}

void test_job_failures_stop_at_each_instruction() {
  struct Case { JobType type; uint8_t phase; bool writeFailure; };
  const Case cases[] = {
      {JobType::SetWiper, 0, true},
      {JobType::ReadSnapshot, 0, false}, {JobType::ReadSnapshot, 1, false},
      {JobType::SetTerminal, 0, false}, {JobType::SetTerminal, 1, true},
      {JobType::IncrementWiper, 0, true}, {JobType::IncrementWiper, 1, true},
      {JobType::DecrementWiper, 0, true}, {JobType::DecrementWiper, 1, true},
      {JobType::Recover, 0, false}, {JobType::Recover, 1, false},
  };
  for (const Case& tc : cases) {
    FakeBus bus;
    Driver dev;
    Config cfg = makeConfig(bus);
    TEST_ASSERT_TRUE(dev.begin(cfg).ok());
    if (tc.type == JobType::Recover) {
      bus.readErrorRemaining = cfg.offlineThreshold;
      uint8_t value = 0;
      for (uint8_t n = 0; n < cfg.offlineThreshold; ++n) {
        TEST_ASSERT_FALSE(dev.readWiper(value).ok());
      }
      TEST_ASSERT_EQUAL_UINT8(DriverState::OFFLINE, dev.state());
    }
    TEST_ASSERT_TRUE(startTestJob(dev, tc.type).ok());
    const uint32_t readsBefore = bus.readCalls;
    const uint32_t writesBefore = bus.writeCalls;
    TEST_ASSERT_TRUE(dev.pollJob(bus.nowMs, 0).inProgress());
    TEST_ASSERT_EQUAL_UINT32(readsBefore, bus.readCalls);
    TEST_ASSERT_EQUAL_UINT32(writesBefore, bus.writeCalls);
    for (uint8_t phase = 0; phase < tc.phase; ++phase) {
      TEST_ASSERT_TRUE(dev.pollJob(bus.nowMs, 1).inProgress());
    }
    bus.readError = bus.writeError = Status::Error(Err::I2C_TIMEOUT, "job phase failed", -54);
    if (tc.writeFailure) {
      bus.writeErrorAfterMutationRemaining = 1;
      bus.failAfterAppliedCommands = 1;
    } else {
      bus.failReadCall = bus.readCalls + 1;
    }
    const Status st = dev.pollJob(bus.nowMs, 10);
    TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, st.code);
    TEST_ASSERT_EQUAL_INT32(-54, st.detail);
    const JobSnapshot job = dev.getJobSnapshot();
    TEST_ASSERT_FALSE(job.active);
    TEST_ASSERT_FALSE(job.registersValid);
    TEST_ASSERT_EQUAL_UINT8(tc.phase, job.instructionsCompleted);
    TEST_ASSERT_EQUAL_UINT8(1, job.lastPollInstructions);
    const SettingsSnapshot settings = dev.getSettings();
    TEST_ASSERT_EQUAL(tc.writeFailure, settings.hardwareStateUncertain);
    if (tc.writeFailure) {
      const bool tconFailure = tc.type == JobType::SetTerminal;
      TEST_ASSERT_EQUAL(!tconFailure, settings.cachedTconKnown);
      TEST_ASSERT_EQUAL(tconFailure, settings.cachedWiperKnown);
    }
    TEST_ASSERT_EQUAL_UINT8(tc.type == JobType::Recover ? DriverState::OFFLINE : DriverState::DEGRADED,
                            settings.state);
    if (tc.type == JobType::Recover) {
      TEST_ASSERT_TRUE(settings.consecutiveFailures >= cfg.offlineThreshold);
    }
    TEST_ASSERT_EQUAL_UINT32(tc.phase + 1U,
                            bus.readCalls + bus.writeCalls - readsBefore - writesBefore);
    const uint32_t callsAfter = bus.readCalls + bus.writeCalls;
    TEST_ASSERT_EQUAL_UINT8(Err::I2C_TIMEOUT, dev.pollJob(bus.nowMs, 10).code);
    TEST_ASSERT_EQUAL_UINT32(callsAfter, bus.readCalls + bus.writeCalls);
  }
}

void test_step_chunk_boundaries_and_variant_saturation() {
  const uint8_t counts[] = {1, 63, 64, 65, 128, 129, 192, 255};
  for (Resolution resolution : {Resolution::Bits7, Resolution::Bits8}) {
    for (bool increment : {false, true}) {
      for (uint8_t steps : counts) {
        FakeBus bus;
        bus.resolution = resolution;
        const uint8_t max = Driver::maxWiperCode(resolution);
        bus.wiper = increment ? 0 : max;
        Driver dev;
        TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
        TEST_ASSERT_TRUE((increment ? dev.startIncrementWiperJob(steps) : dev.startDecrementWiperJob(steps)).ok());
        const uint8_t planned = steps <= 64 ? 1 : steps <= 128 ? 2 : steps <= 192 ? 3 : 4;
        TEST_ASSERT_EQUAL_UINT8(planned, dev.getJobSnapshot().instructionsPlanned);
        for (uint8_t poll = 0; poll < planned; ++poll) {
          const Status st = dev.pollJob(0, 255);
          TEST_ASSERT_EQUAL(poll + 1 < planned, st.inProgress());
          TEST_ASSERT_EQUAL(poll + 1 == planned, st.ok());
          TEST_ASSERT_EQUAL_UINT32(poll + 1, bus.writeCalls);
          TEST_ASSERT_EQUAL_UINT8(1, dev.getJobSnapshot().lastPollInstructions);
          TEST_ASSERT_TRUE(bus.writeLenLog[poll] <= 64);
          TEST_ASSERT_EQUAL_HEX8(increment ? 0x04 : 0x08, bus.writeByte0Log[poll]);
        }
        const uint8_t expected = increment ? (steps > max ? max : steps) : (steps > max ? 0 : max - steps);
        TEST_ASSERT_EQUAL_HEX8(expected, bus.wiper);
        TEST_ASSERT_EQUAL_HEX8(expected, dev.getSettings().cachedWiper);
        TEST_ASSERT_TRUE(dev.getSettings().cachedWiperKnown);
        TEST_ASSERT_EQUAL_UINT8(planned, dev.getJobSnapshot().instructionsCompleted);
        TEST_ASSERT_EQUAL_UINT8(steps - 64U * (planned - 1U), bus.writeLenLog[planned - 1U]);

        // The synchronous sender must obey the same transaction bound.
        bus.writeCalls = 0;
        bus.writeLogCount = 0;
        TEST_ASSERT_TRUE((increment ? dev.incrementWiper(steps) : dev.decrementWiper(steps)).ok());
        TEST_ASSERT_EQUAL_UINT32(planned, bus.writeCalls);
        TEST_ASSERT_EQUAL_HEX8(bus.wiper, dev.getSettings().cachedWiper);
      }
    }
  }
}

void test_seven_bit_wiper_job_rejects_out_of_range_without_io() {
  FakeBus bus;
  bus.resolution = Resolution::Bits7;
  bus.wiper = cmd::WIPER_DEFAULT_7BIT;
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
  TEST_ASSERT_EQUAL_UINT8(Err::INVALID_PARAM, dev.startSetWiperJob(0x80).code);
  TEST_ASSERT_FALSE(dev.jobActive());
  TEST_ASSERT_EQUAL_UINT32(2, bus.readCalls);
  TEST_ASSERT_EQUAL_UINT32(0, bus.writeCalls);
  TEST_ASSERT_TRUE(dev.startSetWiperJob(0x7F).ok());
  TEST_ASSERT_TRUE(dev.pollJob(0, 1).ok());
  TEST_ASSERT_EQUAL_HEX8(0x7F, bus.wiper);
}

void test_local_callback_errors_preserve_health_and_certainty() {
  const Err errors[] = {Err::INVALID_CONFIG, Err::INVALID_PARAM, Err::NOT_INITIALIZED, Err::UNSUPPORTED};
  for (Err error : errors) {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeGeneralCallConfig(bus)).ok());
    uint8_t value = 0;
    bus.readErrorRemaining = 1;
    TEST_ASSERT_FALSE(dev.readWiper(value).ok());
    const SettingsSnapshot before = dev.getSettings();
    bus.nowMs += 100;
    bus.readError = bus.writeError = bus.resetStatus = Status::Error(error, "local transport rejection", -55);
    bus.readErrorRemaining = 2;
    bus.writeErrorRemaining = 3;
    TEST_ASSERT_EQUAL_UINT8(error, dev.readWiper(value).code);
    TEST_ASSERT_EQUAL_UINT8(error, dev.readLastAddress(value).code);
    TEST_ASSERT_EQUAL_UINT8(error, dev.writeWiper(0x22).code);
    TEST_ASSERT_EQUAL_UINT8(error, dev.incrementWiper(255).code);
    TEST_ASSERT_EQUAL_UINT8(error, dev.generalCallIncrementWiper().code);
    TEST_ASSERT_EQUAL_UINT8(error, dev.resetI2cState().code);
    const SettingsSnapshot after = dev.getSettings();
    TEST_ASSERT_EQUAL_UINT8(before.state, after.state);
    TEST_ASSERT_EQUAL_UINT8(before.consecutiveFailures, after.consecutiveFailures);
    TEST_ASSERT_EQUAL_UINT32(before.totalFailures, after.totalFailures);
    TEST_ASSERT_EQUAL_UINT32(before.totalSuccess, after.totalSuccess);
    TEST_ASSERT_EQUAL_UINT32(before.lastOkMs, after.lastOkMs);
    TEST_ASSERT_EQUAL_UINT32(before.lastErrorMs, after.lastErrorMs);
    TEST_ASSERT_EQUAL_UINT8(before.lastError.code, after.lastError.code);
    TEST_ASSERT_FALSE(after.hardwareStateUncertain);
    TEST_ASSERT_TRUE(after.cachedWiperKnown);
    TEST_ASSERT_EQUAL_HEX8(before.cachedWiper, after.cachedWiper);
  }
}

namespace {

void assertStatus(const Status& expected, const Status& actual) {
  TEST_ASSERT_EQUAL_UINT8(expected.code, actual.code);
  TEST_ASSERT_EQUAL_INT32(expected.detail, actual.detail);
  TEST_ASSERT_EQUAL_STRING(expected.msg, actual.msg);
}

Config wireConfig(FakeWire& wire, uint8_t address, Resolution resolution) {
  Config cfg;
  cfg.i2cWrite = FakeWire::write;
  cfg.i2cWriteRead = FakeWire::writeRead;
  cfg.i2cUser = &wire;
  cfg.nowMs = FakeWire::nowMs;
  cfg.timeUser = &wire;
  cfg.i2cAddress = address;
  cfg.resolution = resolution;
  return cfg;
}

void assertFrames(const FakeWire& wire, std::initializer_list<FakeWire::Frame> expected) {
  TEST_ASSERT_EQUAL_size_t(expected.size(), wire.frames.size());
  size_t index = 0;
  for (const auto& frame : expected) {
    const auto& actual = wire.frames[index++];
    TEST_ASSERT_EQUAL_HEX8(frame.address, actual.address);
    TEST_ASSERT_EQUAL_size_t(frame.asked, actual.asked);
    TEST_ASSERT_EQUAL_size_t(frame.sent.size(), actual.sent.size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(frame.sent.data(), actual.sent.data(), frame.sent.size());
  }
}

void checkRecovery(bool job, DriverState start, Err secondRead, uint8_t threshold = 3) {
  struct RecoveryBus : FakeBus {
    Driver dev;
    SettingsSnapshot beforeTcon;
  } bus;
  Driver& dev = bus.dev;
  Config cfg = makeConfig(bus);
  cfg.offlineThreshold = threshold;
  // Observe synchronous recovery at the same boundary as a one-instruction poll.
  cfg.i2cWriteRead = [](uint8_t addr, const uint8_t* tx, size_t len, uint8_t* rx,
                        size_t asked, uint32_t timeout, void* user) {
    auto& self = *static_cast<RecoveryBus*>(static_cast<FakeBus*>(user));
    if (len == 1 && tx[0] == 0x4C && self.dev.isInitialized()) {
      self.beforeTcon = self.dev.getSettings();
      self.nowMs = 3000;
    }
    return fakeWriteRead(addr, tx, len, rx, asked, timeout, user);
  };
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  const bool pending = start != DriverState::READY;
  if (pending) {
    bus.writeError = Status::Error(Err::I2C_TIMEOUT, "TCON applied", -61);
    bus.writeErrorAfterMutationRemaining = 1;
    assertStatus(bus.writeError, dev.writeTcon(0xF7));
    TEST_ASSERT_EQUAL_HEX8(0xF7, bus.tcon);
    TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
  }
  TEST_ASSERT_EQUAL_UINT8(start, dev.state());
  bus.wiper = 0x26;
  bus.nowMs = 2000;
  if (secondRead != Err::OK) {
    bus.failReadCall = bus.readCalls + 2;
    bus.readError = Status::Error(secondRead, "TCON rejected", -62);
  }

  auto checkPartial = [&](const SettingsSnapshot& s) {
    TEST_ASSERT_EQUAL_UINT8(start, s.state);
    TEST_ASSERT_EQUAL_UINT8(start == DriverState::OFFLINE ? threshold : 0, s.consecutiveFailures);
    TEST_ASSERT_EQUAL_UINT32(1, s.totalSuccess);
    TEST_ASSERT_EQUAL_UINT32(pending ? 1 : 0, s.totalFailures);
    TEST_ASSERT_EQUAL_UINT32(2000, s.lastOkMs);
    TEST_ASSERT_EQUAL_UINT32(pending ? 1000 : 0, s.lastErrorMs);
    assertStatus(pending ? bus.writeError : Status::Ok(), s.lastError);
    TEST_ASSERT_TRUE(s.cachedWiperKnown);
    TEST_ASSERT_EQUAL_HEX8(0x26, s.cachedWiper);
    TEST_ASSERT_TRUE(s.addressPointerKnown);
    TEST_ASSERT_EQUAL_HEX8(0x00, s.addressPointer);
    // The Wiper is not at its last known value, so TCON is unproven in any case.
    TEST_ASSERT_FALSE(s.cachedTconKnown);
    TEST_ASSERT_EQUAL_HEX8(0xFF, s.cachedTcon);
    TEST_ASSERT_TRUE(s.hardwareStateUncertain);
    if (pending) {
      assertStatus(bus.writeError, s.hardwareStateUncertainError);
    } else {
      TEST_ASSERT_EQUAL_UINT8(Err::REGISTER_MISMATCH, s.hardwareStateUncertainError.code);
    }
  };

  Status result;
  if (job) {
    TEST_ASSERT_TRUE(dev.startRecoverJob().ok());
    TEST_ASSERT_TRUE(dev.pollJob(10, 1).inProgress());
    checkPartial(dev.getSettings());
    result = dev.pollJob(11, 1);
    const JobSnapshot done = dev.getJobSnapshot();
    TEST_ASSERT_FALSE(done.active);
    TEST_ASSERT_EQUAL(secondRead == Err::OK, done.registersValid);
    assertStatus(result, done.status);
  } else {
    result = dev.recover();
  }
  checkPartial(bus.beforeTcon);
  assertStatus(secondRead == Err::OK ? Status::Ok() : bus.readError, result);
  TEST_ASSERT_EQUAL_UINT32(4, bus.readCalls);
  const SettingsSnapshot after = dev.getSettings();
  if (secondRead == Err::OK) {
    TEST_ASSERT_EQUAL_UINT8(DriverState::READY, after.state);
    TEST_ASSERT_EQUAL_UINT8(0, after.consecutiveFailures);
    TEST_ASSERT_EQUAL_UINT32(2, after.totalSuccess);
    TEST_ASSERT_EQUAL_UINT32(3000, after.lastOkMs);
    TEST_ASSERT_TRUE(after.cachedTconKnown);
    TEST_ASSERT_EQUAL_HEX8(pending ? 0xF7 : 0xFF, after.cachedTcon);
    TEST_ASSERT_FALSE(after.hardwareStateUncertain);
  } else if (secondRead == Err::I2C_BUS) {
    TEST_ASSERT_EQUAL_UINT8(threshold == 1 ? DriverState::OFFLINE : DriverState::DEGRADED,
                            after.state);
    TEST_ASSERT_EQUAL_UINT8(job && start == DriverState::OFFLINE ? 2 : 1, after.consecutiveFailures);
    TEST_ASSERT_EQUAL_UINT32(1, after.totalSuccess);
    TEST_ASSERT_EQUAL_UINT32(pending ? 2 : 1, after.totalFailures);
    TEST_ASSERT_EQUAL_UINT32(2000, after.lastOkMs);
    TEST_ASSERT_EQUAL_UINT32(3000, after.lastErrorMs);
    assertStatus(bus.readError, after.lastError);
    TEST_ASSERT_TRUE(after.hardwareStateUncertain);
  } else {
    checkPartial(after);
    if (start == DriverState::DEGRADED) {
      uint8_t value = 0;
      TEST_ASSERT_TRUE(dev.readWiper(value).ok());
      TEST_ASSERT_EQUAL_UINT8(DriverState::READY, dev.state());
      TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
      TEST_ASSERT_TRUE(dev.readTcon(value).ok());
      TEST_ASSERT_EQUAL_HEX8(0xF7, value);
      TEST_ASSERT_FALSE(dev.hardwareStateUncertain());
    }
  }
}

void checkFinishedPoll(bool fail) {
  for (uint8_t budget : {0, 1, 5}) {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    if (fail) {
      bus.failReadCall = bus.readCalls + 2;
      bus.readError = Status::Error(Err::I2C_TIMEOUT, "snapshot TCON", -63);
    }
    TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());
    assertStatus(fail ? bus.readError : Status::Ok(), dev.pollJob(10, 2));
    const JobSnapshot done = dev.getJobSnapshot();
    TEST_ASSERT_FALSE(done.active);
    TEST_ASSERT_EQUAL_UINT8(2, done.lastPollInstructions);
    TEST_ASSERT_EQUAL_UINT8(fail ? 1 : 2, done.instructionsCompleted);
    TEST_ASSERT_EQUAL(!fail, done.registersValid);
    assertStatus(fail ? bus.readError : Status::Ok(), done.status);
    const uint32_t calls = bus.readCalls + bus.writeCalls;

    assertStatus(done.status, dev.pollJob(11, budget));
    const JobSnapshot again = dev.getJobSnapshot();
    TEST_ASSERT_EQUAL_UINT32(calls, bus.readCalls + bus.writeCalls);
    TEST_ASSERT_EQUAL_UINT8(0, again.lastPollInstructions);
    TEST_ASSERT_EQUAL_UINT8(done.type, again.type);
    TEST_ASSERT_EQUAL(done.active, again.active);
    TEST_ASSERT_EQUAL(done.outputChanging, again.outputChanging);
    TEST_ASSERT_EQUAL_UINT8(done.instructionsPlanned, again.instructionsPlanned);
    TEST_ASSERT_EQUAL_UINT8(done.instructionsCompleted, again.instructionsCompleted);
    TEST_ASSERT_EQUAL(done.registersValid, again.registersValid);
    TEST_ASSERT_EQUAL_HEX8(done.registers.wiper, again.registers.wiper);
    TEST_ASSERT_EQUAL_HEX8(done.registers.tcon, again.registers.tcon);
    assertStatus(done.status, again.status);
  }
}

}  // namespace

void test_degraded_recover_retains_state_on_local_tcon_rejection() {
  for (Err error : {Err::INVALID_CONFIG, Err::INVALID_PARAM, Err::NOT_INITIALIZED, Err::UNSUPPORTED}) {
    checkRecovery(false, DriverState::DEGRADED, error);
  }
}

void test_degraded_recover_job_retains_state_on_local_tcon_rejection() {
  for (Err error : {Err::INVALID_CONFIG, Err::INVALID_PARAM, Err::NOT_INITIALIZED, Err::UNSUPPORTED}) {
    checkRecovery(true, DriverState::DEGRADED, error);
  }
}

void test_recover_health_controls() {
  for (bool job : {false, true}) {
    checkRecovery(job, DriverState::READY, Err::UNSUPPORTED);
    checkRecovery(job, DriverState::OFFLINE, Err::UNSUPPORTED, 1);
    checkRecovery(job, DriverState::DEGRADED, Err::I2C_BUS);
    checkRecovery(job, DriverState::READY, Err::I2C_BUS, 1);
    checkRecovery(job, DriverState::OFFLINE, Err::I2C_BUS, 1);
    checkRecovery(job, DriverState::DEGRADED, Err::OK);
    checkRecovery(job, DriverState::OFFLINE, Err::OK, 1);
  }
}

void test_repeat_poll_after_success_reports_zero_attempts() {
  checkFinishedPoll(false);
}

void test_repeat_poll_after_failure_reports_zero_attempts() {
  checkFinishedPoll(true);
}

void test_general_call_literal_frames_and_disabled_silence() {
  FakeWire wire;
  wire.chips = {{0x3C, 0x7F}, {0x3D, 0xFF}};
  Driver dev;
  Config cfg = wireConfig(wire, 0x3C, Resolution::Bits7);
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  wire.frames.clear();
  TEST_ASSERT_EQUAL_UINT8(Err::UNSUPPORTED, dev.generalCallWriteWiper(0x44).code);
  TEST_ASSERT_EQUAL_UINT8(Err::UNSUPPORTED, dev.generalCallWriteTcon(0x07).code);
  TEST_ASSERT_EQUAL_UINT8(Err::UNSUPPORTED, dev.generalCallIncrementWiper().code);
  TEST_ASSERT_EQUAL_UINT8(Err::UNSUPPORTED, dev.generalCallDecrementWiper().code);
  TEST_ASSERT_TRUE(wire.frames.empty());

  cfg.allowGeneralCall = true;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  wire.frames.clear();
  TEST_ASSERT_TRUE(dev.generalCallWriteWiper(0x44).ok());
  TEST_ASSERT_TRUE(dev.generalCallWriteTcon(0x07).ok());
  TEST_ASSERT_TRUE(dev.generalCallIncrementWiper().ok());
  for (const auto& chip : wire.chips) {
    TEST_ASSERT_EQUAL_HEX8(0x45, chip.wiper);
    TEST_ASSERT_EQUAL_HEX8(0xF7, chip.tcon);
  }
  TEST_ASSERT_TRUE(dev.generalCallDecrementWiper().ok());
  TEST_ASSERT_TRUE(dev.generalCallWriteTcon(0xFB).ok());
  for (const auto& chip : wire.chips) {
    TEST_ASSERT_EQUAL_HEX8(0x44, chip.wiper);
    TEST_ASSERT_EQUAL_HEX8(0xFB, chip.tcon);
  }
  assertFrames(wire, {{0x00, {0x80, 0x44}, 0}, {0x00, {0xC0, 0xF7}, 0},
                      {0x00, {0x84}, 0}, {0x00, {0x88}, 0}, {0x00, {0xC0, 0xFB}, 0}});
}

void test_shared_wire_routes_jobs_and_isolates_timeout() {
  FakeWire wire;
  wire.chips = {{0x3C, 0x7F}, {0x3D, 0xFF}};
  Driver a, b;
  TEST_ASSERT_TRUE(a.begin(wireConfig(wire, 0x3C, Resolution::Bits7)).ok());
  TEST_ASSERT_TRUE(b.begin(wireConfig(wire, 0x3D, Resolution::Bits8)).ok());
  TEST_ASSERT_TRUE(a.writeWiper(0x7E).ok());
  TEST_ASSERT_TRUE(b.writeWiper(0xD4).ok());
  TEST_ASSERT_TRUE(a.writeTcon(0xF9).ok());
  TEST_ASSERT_TRUE(b.writeTcon(0xFE).ok());
  TEST_ASSERT_TRUE(a.incrementWiper(2).ok());
  TEST_ASSERT_TRUE(b.decrementWiper(2).ok());
  uint8_t value = 0;
  TEST_ASSERT_TRUE(a.readWiper(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0x7F, value);
  TEST_ASSERT_TRUE(b.readTcon(value).ok());
  TEST_ASSERT_EQUAL_HEX8(0xFE, value);

  TEST_ASSERT_TRUE(a.startReadSnapshotJob().ok());
  TEST_ASSERT_TRUE(b.startReadSnapshotJob().ok());
  TEST_ASSERT_TRUE(a.pollJob(10, 1).inProgress());
  TEST_ASSERT_TRUE(b.pollJob(10, 1).inProgress());
  auto checkPeer = [&](uint8_t pointer, uint32_t successes) {
    const auto& peer = wire.chips[1];
    TEST_ASSERT_EQUAL_HEX8(0xD2, peer.wiper);
    TEST_ASSERT_EQUAL_HEX8(0xFE, peer.tcon);
    TEST_ASSERT_EQUAL_HEX8(pointer, peer.pointer);
    const SettingsSnapshot s = b.getSettings();
    TEST_ASSERT_TRUE(s.cachedWiperKnown);
    TEST_ASSERT_TRUE(s.cachedTconKnown);
    TEST_ASSERT_TRUE(s.addressPointerKnown);
    TEST_ASSERT_EQUAL_HEX8(0xD2, s.cachedWiper);
    TEST_ASSERT_EQUAL_HEX8(0xFE, s.cachedTcon);
    TEST_ASSERT_EQUAL_HEX8(pointer, s.addressPointer);
    TEST_ASSERT_EQUAL_UINT8(DriverState::READY, s.state);
    TEST_ASSERT_EQUAL_UINT32(successes, s.totalSuccess);
    TEST_ASSERT_EQUAL_UINT32(0, s.totalFailures);
    TEST_ASSERT_EQUAL_UINT8(0, s.consecutiveFailures);
    TEST_ASSERT_TRUE(s.lastError.ok());
    TEST_ASSERT_FALSE(s.hardwareStateUncertain);
  };
  checkPeer(0x00, 5);
  wire.fault = {15, true, Status::Error(Err::I2C_TIMEOUT, "TCON response lost", -64)};
  assertStatus(wire.fault.status, a.pollJob(11, 1));
  TEST_ASSERT_FALSE(a.jobActive());
  TEST_ASSERT_FALSE(a.getJobSnapshot().registersValid);
  TEST_ASSERT_EQUAL_UINT8(1, a.getJobSnapshot().instructionsCompleted);
  TEST_ASSERT_EQUAL_HEX8(0x7F, a.getJobSnapshot().registers.wiper);
  TEST_ASSERT_EQUAL_HEX8(0xF9, wire.chips[0].tcon);
  TEST_ASSERT_EQUAL_HEX8(0x04, wire.chips[0].pointer);
  TEST_ASSERT_FALSE(a.getSettings().addressPointerKnown);
  TEST_ASSERT_EQUAL_UINT8(DriverState::DEGRADED, a.state());
  TEST_ASSERT_EQUAL_UINT32(1, a.totalFailures());
  checkPeer(0x00, 5);
  TEST_ASSERT_TRUE(b.jobActive());
  TEST_ASSERT_TRUE(b.pollJob(11, 1).ok());
  const JobSnapshot done = b.getJobSnapshot();
  TEST_ASSERT_TRUE(done.registersValid);
  TEST_ASSERT_EQUAL_HEX8(0xD2, done.registers.wiper);
  TEST_ASSERT_EQUAL_HEX8(0xFE, done.registers.tcon);
  checkPeer(0x04, 6);
  TEST_ASSERT_EQUAL_UINT8(DriverState::DEGRADED, a.state());
  assertFrames(wire, {
      {0x3C, {0x0C}, 2}, {0x3C, {0x4C}, 2}, {0x3D, {0x0C}, 2}, {0x3D, {0x4C}, 2},
      {0x3C, {0x00, 0x7E}, 0}, {0x3D, {0x00, 0xD4}, 0},
      {0x3C, {0x40, 0xF9}, 0}, {0x3D, {0x40, 0xFE}, 0},
      {0x3C, {0x04, 0x04}, 0}, {0x3D, {0x08, 0x08}, 0},
      {0x3C, {0x0C}, 2}, {0x3D, {0x4C}, 2}, {0x3C, {0x0C}, 2}, {0x3D, {0x0C}, 2},
      {0x3C, {0x4C}, 2}, {0x3D, {0x4C}, 2}});
}

void test_a1_capture_of_an_acknowledged_peer_write() {
  FakeWire wire;
  wire.chips = {{0x3C, 0x7F}, {0x3D, 0xFF}};
  Driver peer;
  TEST_ASSERT_TRUE(peer.begin(wireConfig(wire, 0x3D, Resolution::Bits8)).ok());
  TEST_ASSERT_TRUE(peer.writeWiper(0x28).ok());
  // Model DS80000649B issue 1 separately by feeding the ACKed bytes to A1.
  const auto& sent = wire.frames.back().sent;
  FakeChip& affected = wire.chips[0];
  TEST_ASSERT_EQUAL_HEX8(0x3F, affected.wiper);
  TEST_ASSERT_EQUAL_size_t(2, affected.write(sent.data(), sent.size()));
  TEST_ASSERT_EQUAL_HEX8(0x28, affected.wiper);
}

void test_callback_clock_rollover_preserves_health_and_job_progress() {
  struct Boundary { uint32_t before, after; };
  for (const Boundary edge : {Boundary{0x7FFFFFFFu, 0x80000000u}, Boundary{0xFFFFFFFFu, 0u}}) {
    FakeBus bus;
    Driver dev;
    TEST_ASSERT_TRUE(dev.begin(makeConfig(bus)).ok());
    auto checkHealth = [&](uint32_t okMs, uint32_t errorMs, uint32_t successes,
                           uint32_t failures, uint8_t streak) {
      const auto s = dev.getSettings();
      TEST_ASSERT_EQUAL_UINT32(okMs, s.lastOkMs);
      TEST_ASSERT_EQUAL_UINT32(errorMs, s.lastErrorMs);
      TEST_ASSERT_EQUAL_UINT32(successes, s.totalSuccess);
      TEST_ASSERT_EQUAL_UINT32(failures, s.totalFailures);
      TEST_ASSERT_EQUAL_UINT8(streak, s.consecutiveFailures);
      TEST_ASSERT_EQUAL_UINT8(streak ? DriverState::DEGRADED : DriverState::READY, s.state);
      assertStatus(failures ? bus.readError : Status::Ok(), s.lastError);
    };
    uint8_t value = 0;
    bus.nowMs = edge.before - 1;
    TEST_ASSERT_TRUE(dev.readWiper(value).ok());
    checkHealth(edge.before - 1, 0, 1, 0, 0);
    bus.nowMs = edge.before;
    bus.readError = Status::Error(Err::I2C_TIMEOUT, "before boundary", -65);
    bus.readErrorRemaining = 1;
    assertStatus(bus.readError, dev.readWiper(value));
    checkHealth(edge.before - 1, edge.before, 1, 1, 1);

    TEST_ASSERT_TRUE(dev.startReadSnapshotJob().ok());
    const uint32_t reads = bus.readCalls;
    TEST_ASSERT_TRUE(dev.pollJob(10, 1).inProgress());
    TEST_ASSERT_EQUAL_UINT32(reads + 1, bus.readCalls);
    TEST_ASSERT_EQUAL_UINT8(1, dev.getJobSnapshot().lastPollInstructions);
    TEST_ASSERT_EQUAL_UINT8(1, dev.getJobSnapshot().instructionsCompleted);
    checkHealth(edge.before, edge.before, 2, 1, 0);
    bus.nowMs = edge.after;
    TEST_ASSERT_TRUE(dev.pollJob(11, 1).ok());
    TEST_ASSERT_EQUAL_UINT32(reads + 2, bus.readCalls);
    TEST_ASSERT_EQUAL_UINT8(1, dev.getJobSnapshot().lastPollInstructions);
    TEST_ASSERT_EQUAL_UINT8(2, dev.getJobSnapshot().instructionsCompleted);
    TEST_ASSERT_TRUE(dev.getJobSnapshot().registersValid);
    checkHealth(edge.after, edge.before, 3, 1, 0);

    bus.readError = Status::Error(Err::I2C_BUS, "after boundary", -66);
    bus.readErrorRemaining = 1;
    assertStatus(bus.readError, dev.readTcon(value));
    checkHealth(edge.after, edge.after, 3, 2, 1);
    bus.nowMs = edge.after + 1;
    TEST_ASSERT_TRUE(dev.readTcon(value).ok());
    checkHealth(edge.after + 1, edge.after, 4, 2, 0);
  }
}

void test_chip_only_restart_then_step_and_read_only_recovery() {
  struct Variant { Resolution resolution; uint8_t max, por, stepped; };
  const Variant variants[] = {{Resolution::Bits7, 0x7F, 0x3F, 0x40},
                              {Resolution::Bits8, 0xFF, 0x7F, 0x80}};
  for (const auto& variant : variants) {
    for (bool failTcon : {false, true}) {
      FakeWire wire;
      wire.chips.emplace_back(0x3C, variant.max);
      FakeChip& chip = wire.chips[0];
      Driver dev;
      TEST_ASSERT_TRUE(dev.begin(wireConfig(wire, 0x3C, variant.resolution)).ok());
      TEST_ASSERT_TRUE(dev.writeWiper(0x00).ok());
      TEST_ASSERT_TRUE(dev.writeTcon(0xF5).ok());
      TEST_ASSERT_EQUAL_HEX8(0x00, chip.wiper);
      TEST_ASSERT_EQUAL_HEX8(0xF5, chip.tcon);
      TEST_ASSERT_EQUAL_HEX8(0x04, chip.pointer);
      const auto baseline = dev.getSettings();
      TEST_ASSERT_TRUE(baseline.cachedWiperKnown);
      TEST_ASSERT_TRUE(baseline.cachedTconKnown);
      TEST_ASSERT_TRUE(baseline.addressPointerKnown);
      TEST_ASSERT_EQUAL_HEX8(0x00, baseline.cachedWiper);
      TEST_ASSERT_EQUAL_HEX8(0xF5, baseline.cachedTcon);
      TEST_ASSERT_EQUAL_HEX8(0x04, baseline.addressPointer);

      chip.restart();
      TEST_ASSERT_TRUE(dev.isInitialized());
      TEST_ASSERT_EQUAL_HEX8(variant.por, chip.wiper);
      TEST_ASSERT_EQUAL_HEX8(0xFF, chip.tcon);
      TEST_ASSERT_EQUAL_HEX8(0x00, chip.pointer);
      wire.frames.clear();
      TEST_ASSERT_TRUE(dev.incrementWiper().ok());
      assertFrames(wire, {{0x3C, {0x04}, 0}});
      TEST_ASSERT_EQUAL_HEX8(variant.stepped, chip.wiper);

      if (failTcon) {
        wire.fault = {3, false, Status::Error(Err::I2C_TIMEOUT, "TCON lost", -67)};
        assertStatus(wire.fault.status, dev.recover());
        assertFrames(wire, {{0x3C, {0x04}, 0}, {0x3C, {0x0C}, 2}, {0x3C, {0x4C}, 2}});
        const auto partial = dev.getSettings();
        TEST_ASSERT_EQUAL_UINT8(DriverState::DEGRADED, partial.state);
        TEST_ASSERT_TRUE(partial.cachedWiperKnown);
        TEST_ASSERT_EQUAL_HEX8(variant.stepped, partial.cachedWiper);
        TEST_ASSERT_EQUAL_HEX8(0x00, chip.pointer);
        TEST_ASSERT_FALSE(partial.addressPointerKnown);
      }
      wire.frames.clear();
      TEST_ASSERT_TRUE(dev.recover().ok());
      assertFrames(wire, {{0x3C, {0x0C}, 2}, {0x3C, {0x4C}, 2}});
      const auto recovered = dev.getSettings();
      TEST_ASSERT_EQUAL_UINT8(DriverState::READY, recovered.state);
      TEST_ASSERT_TRUE(recovered.cachedWiperKnown);
      TEST_ASSERT_TRUE(recovered.cachedTconKnown);
      TEST_ASSERT_TRUE(recovered.addressPointerKnown);
      TEST_ASSERT_EQUAL_HEX8(variant.stepped, recovered.cachedWiper);
      TEST_ASSERT_EQUAL_HEX8(0xFF, recovered.cachedTcon);
      TEST_ASSERT_EQUAL_HEX8(0x04, recovered.addressPointer);
      TEST_ASSERT_EQUAL_HEX8(0x04, chip.pointer);
    }
  }
}

void test_wire_random_read_uses_repeated_start_and_distinct_addresses() {
  const uint8_t tx = 0x0C;
  const uint8_t data[] = {0, 0x45};
  uint8_t rx[4] = {};
  Wire._setReadData(data, sizeof(data));
  TEST_ASSERT_TRUE(transport::wireWriteRead(0x3D, &tx, 1, rx, 2, 10, &Wire).ok());
  TEST_ASSERT_FALSE(Wire.lastStop());
  TEST_ASSERT_TRUE(Wire.lastReadRepeatedStart());
  TEST_ASSERT_EQUAL_HEX8(0x3D, Wire.lastWriteAddress());
  TEST_ASSERT_EQUAL_HEX8(0x3D, Wire.lastReadAddress());
  TEST_ASSERT_EQUAL_UINT32(1, Wire.beginTransmissionCalls());
  TEST_ASSERT_EQUAL_UINT32(1, Wire.endTransmissionCalls());
  TEST_ASSERT_EQUAL_UINT32(1, Wire.requestFromCalls());
  TEST_ASSERT_EQUAL_HEX8(0x45, rx[1]);

  TEST_ASSERT_TRUE(transport::wireWrite(0, &tx, 1, 10, &Wire).ok());
  TEST_ASSERT_TRUE(Wire.lastStop());
  TEST_ASSERT_EQUAL_HEX8(0, Wire.lastWriteAddress());
  TEST_ASSERT_TRUE(transport::wireWriteRead(0x3E, nullptr, 0, rx, 2, 10, &Wire).ok());
  TEST_ASSERT_FALSE(Wire.lastReadRepeatedStart());
  TEST_ASSERT_EQUAL_HEX8(0x3E, Wire.lastReadAddress());
  TEST_ASSERT_EQUAL_UINT32(2, Wire.beginTransmissionCalls());
  TEST_ASSERT_EQUAL_UINT32(2, Wire.endTransmissionCalls());

  const uint8_t shortData[] = {0x69};
  Wire._setReadData(shortData, sizeof(shortData));
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_ERROR,
                         transport::wireWriteRead(0x3C, &tx, 1, rx, 4, 10, &Wire).code);
  TEST_ASSERT_EQUAL_INT(1, Wire.available());
  TEST_ASSERT_EQUAL_HEX8(0x69, Wire.read());
  TEST_ASSERT_EQUAL_INT(0, Wire.available());
  TEST_ASSERT_EQUAL_INT(-1, Wire.read());

  Wire._setEndTransmissionResult(3);
  const uint32_t requestsBefore = Wire.requestFromCalls();
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_NACK_DATA,
                         transport::wireWriteRead(0x3C, &tx, 1, rx, 2, 10, &Wire).code);
  TEST_ASSERT_EQUAL_UINT32(requestsBefore, Wire.requestFromCalls());
  TEST_ASSERT_FALSE(Wire.lastStop());
}

void test_esp32_wire_ambiguous_nack_preserves_uncertainty() {
  FakeBus bus;
  Config cfg = makeConfig(bus);
  cfg.i2cWrite = [](uint8_t addr, const uint8_t* data, size_t len,
                    uint32_t timeoutMs, void*) -> Status {
    return transport::wireWrite(addr, data, len, timeoutMs, &Wire);
  };
  Driver dev;
  TEST_ASSERT_TRUE(dev.begin(cfg).ok());
  Wire._setEndTransmissionResult(2);
  const Status st = dev.writeWiper(0x33);
  TEST_ASSERT_EQUAL_UINT8(Err::I2C_ERROR, st.code);
  TEST_ASSERT_EQUAL_INT32(2, st.detail);
  TEST_ASSERT_TRUE(dev.hardwareStateUncertain());
  TEST_ASSERT_FALSE(dev.getSettings().cachedWiperKnown);
  TEST_ASSERT_EQUAL_UINT32(1, Wire.endTransmissionCalls());
}

void runChipModelTests();  // test_chip_model.cpp
void runBusTests();         // test_bus.cpp

int main() {
  UNITY_BEGIN();

  RUN_TEST(test_startup_orders_from_current_and_requested_connections);
  RUN_TEST(test_failed_begin_baseline_paths_clear_runtime_state);
  RUN_TEST(test_poll_without_a_started_job_is_invalid);
  RUN_TEST(test_job_busy_offline_and_end_guards_are_bus_silent);
  RUN_TEST(test_job_failures_stop_at_each_instruction);
  RUN_TEST(test_step_chunk_boundaries_and_variant_saturation);
  RUN_TEST(test_seven_bit_wiper_job_rejects_out_of_range_without_io);
  RUN_TEST(test_local_callback_errors_preserve_health_and_certainty);
  RUN_TEST(test_degraded_recover_retains_state_on_local_tcon_rejection);
  RUN_TEST(test_degraded_recover_job_retains_state_on_local_tcon_rejection);
  RUN_TEST(test_recover_health_controls);
  RUN_TEST(test_repeat_poll_after_success_reports_zero_attempts);
  RUN_TEST(test_repeat_poll_after_failure_reports_zero_attempts);
  RUN_TEST(test_general_call_literal_frames_and_disabled_silence);
  RUN_TEST(test_shared_wire_routes_jobs_and_isolates_timeout);
  RUN_TEST(test_a1_capture_of_an_acknowledged_peer_write);
  RUN_TEST(test_callback_clock_rollover_preserves_health_and_job_progress);
  RUN_TEST(test_chip_only_restart_then_step_and_read_only_recovery);
  RUN_TEST(test_wire_random_read_uses_repeated_start_and_distinct_addresses);
  RUN_TEST(test_esp32_wire_ambiguous_nack_preserves_uncertainty);

  RUN_TEST(test_status_ok_and_error);
  RUN_TEST(test_command_constants);
  RUN_TEST(test_config_defaults);
  RUN_TEST(test_begin_rejects_invalid_config);
  RUN_TEST(test_begin_preserves_transport_status_except_address_nack);
  RUN_TEST(test_begin_address_matrix);
  RUN_TEST(test_begin_reads_and_caches_registers);
  RUN_TEST(test_begin_accepts_its_own_config_reference);
  RUN_TEST(test_driver_state_alias_matches_state);
  RUN_TEST(test_get_settings_is_cache_only_and_bus_silent);
  RUN_TEST(test_read_snapshot_does_not_partially_overwrite_output_on_failure);
  RUN_TEST(test_begin_without_initial_writes_is_read_only);
  RUN_TEST(test_device_info_and_resistance_helpers);
  RUN_TEST(test_silicon_errata_info);
  RUN_TEST(test_device_model_defaults_for_variants_and_registers);
  RUN_TEST(test_begin_require_power_on_defaults);
  RUN_TEST(test_begin_optional_initial_writes);
  RUN_TEST(test_begin_initial_wiper_write_is_explicit_opt_in);
  RUN_TEST(test_begin_initial_tcon_success_then_wiper_mutate_fail_is_recoverable);
  RUN_TEST(test_begin_initial_tcon_mutate_fail_is_recoverable);
  RUN_TEST(test_begin_initial_write_pre_mutation_failure_does_not_set_uncertainty);
  RUN_TEST(test_recover_after_failed_startup_write_reads_volatile_state);
  RUN_TEST(test_failed_begin_clears_stale_runtime_snapshot);
  RUN_TEST(test_end_resets_lifecycle_without_device_io);
  RUN_TEST(test_read_write_wiper);
  RUN_TEST(test_wire_protocol_frames);
  RUN_TEST(test_variant_wiper_code_matrix);
  RUN_TEST(test_increment_decrement_clamp_and_cache);
  RUN_TEST(test_tcon_write_sanitizes_reserved_bits);
  RUN_TEST(test_terminal_helpers);
  RUN_TEST(test_job_set_wiper_is_one_instruction_and_blocks_interleaving);
  RUN_TEST(test_job_snapshot_respects_instruction_budget);
  RUN_TEST(test_job_terminal_setter_is_visible_read_modify_write);
  RUN_TEST(test_job_terminal_setter_noop_consumes_read_only);
  RUN_TEST(test_job_step_sequence_runs_one_chunk_per_poll);
  RUN_TEST(test_job_step_failure_stops_remaining_chunks_and_marks_uncertain);
  RUN_TEST(test_recover_job_keeps_offline_latch_until_full_readback);
  RUN_TEST(test_direct_register_access_rejects_reserved);
  RUN_TEST(test_read_last_address);
  RUN_TEST(test_addressed_timeout_loses_selection_before_or_after_command);
  RUN_TEST(test_rejected_addressed_frames_require_valid_reselection);
  RUN_TEST(test_probe_timeout_loses_selection_without_tracking_health);
  RUN_TEST(test_unknown_last_read_cannot_verify_pending_wiper_write);
  RUN_TEST(test_address_pointer_guards_preserve_selection_until_transfer);
  RUN_TEST(test_snapshot_second_read_timeout_loses_selection);
  RUN_TEST(test_i2c_reset_and_restore_defaults);
  RUN_TEST(test_i2c_reset_ok_from_degraded_does_not_mark_ready_without_device_read);
  RUN_TEST(test_i2c_reset_ok_then_device_read_success_returns_ready);
  RUN_TEST(test_i2c_reset_reports_unsupported_without_callback);
  RUN_TEST(test_general_call_helpers);
  RUN_TEST(test_general_call_success_does_not_prove_local_health_or_stale_pointer);
  RUN_TEST(test_general_call_disabled_by_default_without_bus_io);
  RUN_TEST(test_write_wiper_pre_mutation_failure_does_not_set_uncertainty);
  RUN_TEST(test_write_wiper_mutate_then_fail_marks_uncertain);
  RUN_TEST(test_write_tcon_mutate_then_fail_marks_uncertain);
  RUN_TEST(test_write_register_mutate_then_fail_marks_target_cache_uncertain);
  RUN_TEST(test_increment_decrement_partial_failure_marks_uncertain);
  RUN_TEST(test_general_call_mutate_then_fail_marks_uncertain);
  RUN_TEST(test_successful_readback_clears_uncertainty_only_after_all_unknown_verified);
  RUN_TEST(test_probe_does_not_update_health_but_recover_does);
  RUN_TEST(test_probe_preserves_transport_status_except_address_nack);
  RUN_TEST(test_probe_preserves_register_mismatch);
  RUN_TEST(test_recover_preserves_transport_status_detail);
  RUN_TEST(test_recover_keeps_uncertainty_until_all_unknown_registers_verified);
  RUN_TEST(test_offline_threshold);
  RUN_TEST(test_offline_blocks_no_operation);
  RUN_TEST(test_recover_is_explicit_path_out_of_offline);
  RUN_TEST(test_failed_recover_from_offline_reasserts_latch_after_partial_success);
  RUN_TEST(test_offline_threshold_zero_normalizes_to_one);
  RUN_TEST(test_read_msb_mismatch_is_reported);
  RUN_TEST(test_hv31_wiper_readback_exceeding_resolution_is_rejected);
  RUN_TEST(test_tcon_readback_reserved_bits_must_be_high);
  RUN_TEST(test_tracked_read_msb_mismatch_updates_health);
  RUN_TEST(test_require_read_msb_zero_can_be_disabled);
  RUN_TEST(test_zero_step_commands_are_noops);
  RUN_TEST(test_failed_bus_reset_updates_health);
  RUN_TEST(test_conversions);
  RUN_TEST(test_fraction_endpoint_matrix_by_variant);
  RUN_TEST(test_fraction_read_write_helpers);
  RUN_TEST(test_operations_reject_before_begin);
  RUN_TEST(test_restore_defaults_writes_wiper_before_tcon);
  RUN_TEST(test_zero_step_job_does_not_publish_a_stale_snapshot);
  RUN_TEST(test_general_call_disabled_reports_unsupported_even_when_offline);
  RUN_TEST(test_terminal_mode_and_terminal_bits_round_trip);
  RUN_TEST(test_example_transport_maps_wire_errors_and_read_only_transactions);

  runChipModelTests();
  runBusTests();

  return UNITY_END();
}
