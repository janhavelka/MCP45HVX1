// Driver tests against the chip model: what the driver may believe about the chip after faults, restarts and refused
// calls, and the literal tables of DS20005304B. test_basic.cpp calls runChipModelTests().
#include <unity.h>

#include <random>

#include "../FakeMcp45hvx1.h"
#include "MCP45HVX1/MCP45HVX1.h"

using namespace MCP45HVX1;

namespace {

using Driver = ::MCP45HVX1::MCP45HVX1;
using Bytes = std::vector<uint8_t>;

#define EQUAL_CODE(expected, status) \
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(expected), static_cast<uint8_t>((status).code))
#define GOOD(status) EQUAL_CODE(Err::OK, status)

const Status TIMED_OUT = Status::Error(Err::I2C_TIMEOUT, "timeout", -7);

/// One chip, its wire and a started driver.
struct Bench {
  explicit Bench(bool isEightBit = true, uint8_t address = 0x3C) {
    wire.chips = {{address, static_cast<uint8_t>(isEightBit ? 0xFF : 0x7F)}};
    wire.clock = 1000;
    config.i2cWrite = FakeWire::write;
    config.i2cWriteRead = FakeWire::writeRead;
    config.i2cUser = &wire;
    config.nowMs = FakeWire::nowMs;
    config.timeUser = &wire;
    config.i2cAddress = address;
    config.resolution = isEightBit ? Resolution::Bits8 : Resolution::Bits7;
    config.allowGeneralCall = true;
  }
  FakeChip& chip() { return wire.chips[0]; }
  void begin() {
    GOOD(dev.begin(config));
    wire.frames.clear();
  }
  void expectFrame(size_t index, uint8_t address, const Bytes& sent, size_t asked = 0) const {
    TEST_ASSERT_TRUE(index < wire.frames.size());
    TEST_ASSERT_EQUAL_HEX8(address, wire.frames[index].address);
    TEST_ASSERT_TRUE(sent == wire.frames[index].sent);
    TEST_ASSERT_EQUAL_UINT32(asked, wire.frames[index].asked);
  }
  bool trusts(uint8_t reg) const {
    const SettingsSnapshot s = dev.getSettings();
    return reg == 0x00 ? s.cachedWiperKnown : s.cachedTconKnown;
  }

  FakeWire wire;
  Config config;
  Driver dev;
};

bool equal(const Status& a, const Status& b) { return a.code == b.code && a.detail == b.detail && a.msg == b.msg; }
bool equal(const SettingsSnapshot& a, const SettingsSnapshot& b) {
  return a.state == b.state && a.initialized == b.initialized && a.lastOkMs == b.lastOkMs && a.lastErrorMs == b.lastErrorMs &&
         equal(a.lastError, b.lastError) && a.hardwareStateUncertain == b.hardwareStateUncertain &&
         equal(a.hardwareStateUncertainError, b.hardwareStateUncertainError) && a.consecutiveFailures == b.consecutiveFailures &&
         a.totalFailures == b.totalFailures && a.totalSuccess == b.totalSuccess && a.cachedWiperKnown == b.cachedWiperKnown &&
         a.cachedWiper == b.cachedWiper && a.cachedTconKnown == b.cachedTconKnown && a.cachedTcon == b.cachedTcon &&
         a.addressPointerKnown == b.addressPointerKnown && a.addressPointer == b.addressPointer;
}

// Every constant of CommandTable.h with its literal value. tools/check_driver_tables.py finds a constant without a row.
void test_command_table_matches_the_data_sheet() {
  struct Row { const char* name; uint32_t value; uint32_t literal; const char* place; };
#define CONSTANT(name, literal, place) {#name, cmd::name, literal, "DS20005304B " place}
  const Row rows[] = {
      CONSTANT(DEFAULT_ADDRESS, 0x3CU, "Table 6-2"),
      CONSTANT(MIN_ADDRESS, 0x3CU, "Table 6-2"),
      CONSTANT(MAX_ADDRESS, 0x3FU, "Table 6-2"),
      CONSTANT(GENERAL_CALL_ADDRESS, 0x00U, "6.2.7"),
      CONSTANT(REG_WIPER0, 0x00U, "Table 4-7"),
      CONSTANT(REG_TCON0, 0x04U, "Table 4-7"),
      CONSTANT(READ_RESPONSE_LEN, 2U, "7.5"),
      CONSTANT(READ_MSB_INDEX, 0U, "7.5"),
      CONSTANT(READ_LSB_INDEX, 1U, "7.5"),
      CONSTANT(WIPER_MAX_7BIT, 0x7FU, "Table 7-4"),
      CONSTANT(WIPER_MAX_8BIT, 0xFFU, "Table 7-4"),
      CONSTANT(WIPER_DEFAULT_7BIT, 0x3FU, "Table 4-6"),
      CONSTANT(WIPER_DEFAULT_8BIT, 0x7FU, "Table 4-6"),
      CONSTANT(WIPER_ZERO, 0x00U, "Table 7-5"),
      CONSTANT(TCON_DEFAULT, 0xFFU, "Register 4-1"),
      CONSTANT(TCON_RESERVED_MASK, 0xF0U, "Register 4-1"),
      CONSTANT(TCON_R0HW, 0x08U, "Register 4-1"),
      CONSTANT(TCON_R0A, 0x04U, "Register 4-1"),
      CONSTANT(TCON_R0W, 0x02U, "Register 4-1"),
      CONSTANT(TCON_R0B, 0x01U, "Register 4-1"),
      CONSTANT(TCON_TERMINAL_MASK, 0x07U, "Register 4-1"),
      CONSTANT(TCON_IMPLEMENTED_MASK, 0x0FU, "Register 4-1"),
      CONSTANT(TCON_SHUTDOWN, 0xF7U, "Register 4-1"),
      CONSTANT(TCON_POTENTIOMETER, 0xFFU, "Register 4-1"),
      CONSTANT(TCON_RHEOSTAT_B_TO_W, 0xFBU, "Register 4-1"),
      CONSTANT(TCON_RHEOSTAT_A_TO_W, 0xFEU, "Register 4-1"),
      CONSTANT(TCON_WIPER_FLOATING, 0xFDU, "Register 4-1"),
      CONSTANT(MAX_COMMAND_CHUNK, 64U, "no limit in 7.4.2 and 7.6, bound of the driver"),
      CONSTANT(MAX_READS, 32U, "no limit in 7.5.2, bound of the driver"),
      CONSTANT(GC_WRITE_WIPER0, 0x80U, "Table 6-3"),
      CONSTANT(GC_WRITE_TCON0, 0xC0U, "Table 6-3"),
      CONSTANT(GC_INCREMENT_WIPER0, 0x84U, "Table 6-3"),
      CONSTANT(GC_DECREMENT_WIPER0, 0x88U, "Table 6-3"),
  };
#undef CONSTANT
  for (const Row& row : rows) TEST_ASSERT_EQUAL_HEX32_MESSAGE(row.literal, row.value, row.name);
  TEST_ASSERT_EQUAL_HEX8(0x00, cmd::makeCommand(0x00, cmd::Command::WriteData));  // Figure 7-1
  TEST_ASSERT_EQUAL_HEX8(0x04, cmd::makeCommand(0x00, cmd::Command::Increment));
  TEST_ASSERT_EQUAL_HEX8(0x08, cmd::makeCommand(0x00, cmd::Command::Decrement));
  TEST_ASSERT_EQUAL_HEX8(0x0C, cmd::makeCommand(0x00, cmd::Command::ReadData));
  TEST_ASSERT_EQUAL_HEX8(0x40, cmd::makeCommand(0x04, cmd::Command::WriteData));
  TEST_ASSERT_EQUAL_HEX8(0x4C, cmd::makeCommand(0x04, cmd::Command::ReadData));
  TEST_ASSERT_EQUAL_UINT32(5000, Driver::nominalResistanceOhms(ResistanceOption::R5K));  // Order codes, 1.0
  TEST_ASSERT_EQUAL_UINT32(10000, Driver::nominalResistanceOhms(ResistanceOption::R10K));
  TEST_ASSERT_EQUAL_UINT32(50000, Driver::nominalResistanceOhms(ResistanceOption::R50K));
  TEST_ASSERT_EQUAL_UINT32(100000, Driver::nominalResistanceOhms(ResistanceOption::R100K));
}

void test_every_documented_value_is_accepted_and_no_other() {
  for (const bool isEightBit : {false, true}) {
    for (uint8_t address = 0x3C; address <= 0x3F; ++address) {
      Bench b(isEightBit, address);
      b.begin();
      for (unsigned code = 0; code <= 0xFF; ++code) {
        const bool isValid = isEightBit || code <= 0x7F;
        b.wire.frames.clear();
        EQUAL_CODE(isValid ? Err::OK : Err::INVALID_PARAM, b.dev.writeWiper(static_cast<uint8_t>(code)));
        TEST_ASSERT_EQUAL_UINT32(isValid ? 1 : 0, b.wire.frames.size());
        if (isValid) b.expectFrame(0, address, {0x00, static_cast<uint8_t>(code)});
        if (isValid) TEST_ASSERT_EQUAL_HEX8(code, b.chip().wiper);
      }
      for (unsigned value = 0; value <= 0xFF; ++value) {
        b.wire.frames.clear();
        GOOD(b.dev.writeTcon(static_cast<uint8_t>(value)));
        b.expectFrame(0, address, {0x40, static_cast<uint8_t>(0xF0 | value)});
      }
      for (unsigned reg = 0; reg <= 0xFF; ++reg) {
        if (reg == 0x00 || reg == 0x04) continue;
        uint8_t value = 0xA5;
        b.wire.frames.clear();
        EQUAL_CODE(Err::INVALID_PARAM, b.dev.readRegister(static_cast<uint8_t>(reg), value));
        EQUAL_CODE(Err::INVALID_PARAM, b.dev.writeRegister(static_cast<uint8_t>(reg), 0x00));
        TEST_ASSERT_EQUAL_HEX8(0xA5, value);
        TEST_ASSERT_TRUE(b.wire.frames.empty());
      }
      b.wire.frames.clear();
      GOOD(b.dev.incrementWiper());
      GOOD(b.dev.decrementWiper());
      uint8_t value = 0;
      GOOD(b.dev.readWiper(value));
      GOOD(b.dev.readLastAddress(value));
      b.expectFrame(0, address, {0x04});
      b.expectFrame(1, address, {0x08});
      b.expectFrame(2, address, {0x0C}, 2);
      b.expectFrame(3, address, {}, 2);
    }
  }
  Bench b;
  for (const uint8_t address : {0x00, 0x3B, 0x40, 0x78}) {
    b.config.i2cAddress = address;
    EQUAL_CODE(Err::INVALID_CONFIG, b.dev.begin(b.config));
  }
  b.config.i2cAddress = 0x3C;
  b.config.i2cWrite = nullptr;
  EQUAL_CODE(Err::INVALID_CONFIG, b.dev.begin(b.config));
  TEST_ASSERT_TRUE(b.wire.frames.empty());
}

void test_each_terminal_call_changes_its_own_bit() {
  const struct { Terminal terminal; uint8_t open; } rows[] = {{Terminal::A, 0xFB}, {Terminal::W, 0xFD}, {Terminal::B, 0xFE}};
  for (const auto& row : rows) {
    Bench b;
    b.begin();
    bool isOn = true;
    GOOD(b.dev.setTerminalEnabled(row.terminal, false));
    TEST_ASSERT_EQUAL_HEX8(row.open, b.chip().tcon);
    GOOD(b.dev.getTerminalEnabled(row.terminal, isOn));
    TEST_ASSERT_FALSE(isOn);
    GOOD(b.dev.setTerminalEnabled(row.terminal, true));
    TEST_ASSERT_EQUAL_HEX8(0xFF, b.chip().tcon);
    GOOD(b.dev.startSetTerminalJob(row.terminal, false));
    GOOD(b.dev.pollJob(0, 2));
    TEST_ASSERT_EQUAL_HEX8(row.open, b.chip().tcon);
  }
  Bench b;
  b.begin();
  GOOD(b.dev.setSoftwareShutdown(true));
  TEST_ASSERT_EQUAL_HEX8(0xF7, b.chip().tcon);
  GOOD(b.dev.setSoftwareShutdown(false));
  TEST_ASSERT_EQUAL_HEX8(0xFF, b.chip().tcon);
  GOOD(b.dev.writeWiperFraction(0.75f));
  TEST_ASSERT_EQUAL_HEX8(0xBF, b.chip().wiper);
}

// OFFLINE is a label: five failures in a row set it, a good transfer clears it, no call is refused.
void test_offline_refuses_no_call() {
  const struct { Status (*call)(Driver&); } calls[] = {
      {[](Driver& d) { uint8_t v; return d.readWiper(v); }},
      {[](Driver& d) { uint8_t v; return d.readTcon(v); }},
      {[](Driver& d) { uint8_t v; return d.readRegister(0x04, v); }},
      {[](Driver& d) { uint8_t v; return d.readLastAddress(v); }},
      {[](Driver& d) { uint8_t v[2]; return d.readContinuous(0x00, v, 2); }},
      {[](Driver& d) { RegisterSnapshot s; return d.readSnapshot(s); }},
      {[](Driver& d) { return d.writeWiper(0x11); }},
      {[](Driver& d) { return d.writeTcon(0xF0); }},
      {[](Driver& d) { return d.incrementWiper(); }},
      {[](Driver& d) { return d.decrementWiper(); }},
      {[](Driver& d) { const RegisterCommand c; return d.sendCommands(&c, 1); }},
      {[](Driver& d) { return d.setTerminalMode(TerminalMode::Shutdown); }},
      {[](Driver& d) { return d.setTerminalEnabled(Terminal::W, false); }},
      {[](Driver& d) { return d.restorePowerOnDefaults(); }},
      {[](Driver& d) { return d.recover(); }},
      {[](Driver& d) { const Status s = d.startSetWiperJob(0x22); return s.ok() ? d.pollJob(0, 9) : s; }},
      {[](Driver& d) { const Status s = d.startReadSnapshotJob(); return s.ok() ? d.pollJob(0, 9) : s; }},
      {[](Driver& d) { const Status s = d.startSetTerminalJob(Terminal::A, false); return s.ok() ? d.pollJob(0, 9) : s; }},
      {[](Driver& d) { const Status s = d.startIncrementWiperJob(3); return s.ok() ? d.pollJob(0, 9) : s; }},
      {[](Driver& d) { const Status s = d.startDecrementWiperJob(3); return s.ok() ? d.pollJob(0, 9) : s; }},
  };
  for (const auto& row : calls) {
    Bench b;
    b.begin();
    uint8_t value = 0;
    b.chip().isPowered = false;
    for (unsigned failure = 1; failure <= 5; ++failure) {
      EQUAL_CODE(Err::I2C_NACK_ADDR, b.dev.readWiper(value));
      TEST_ASSERT_TRUE(b.dev.state() == (failure < 5 ? DriverState::DEGRADED : DriverState::OFFLINE));
    }
    TEST_ASSERT_FALSE(b.dev.isOnline());
    b.chip().isPowered = true;
    b.wire.frames.clear();
    GOOD(row.call(b.dev));
    TEST_ASSERT_FALSE(b.wire.frames.empty());
    TEST_ASSERT_TRUE(b.dev.state() == DriverState::READY);
    TEST_ASSERT_EQUAL_UINT8(0, b.dev.consecutiveFailures());
    TEST_ASSERT_EQUAL_UINT32(5, b.dev.totalFailures());
  }
  // The broadcast is sent too. Its acknowledge can come from another device, so it clears nothing.
  Bench b;
  b.config.busReset = [](void*) { return Status::Ok(); };
  b.begin();
  for (unsigned i = 0; i < 5; ++i) {
    b.wire.failLater(0, 0, TIMED_OUT);
    EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.generalCallWriteWiper(0x10));
  }
  GOOD(b.dev.generalCallWriteWiper(0x44));
  GOOD(b.dev.generalCallWriteTcon(0xFB));
  GOOD(b.dev.generalCallIncrementWiper());
  GOOD(b.dev.generalCallDecrementWiper());
  TEST_ASSERT_EQUAL_HEX8(0x44, b.chip().wiper);
  TEST_ASSERT_TRUE(b.dev.state() == DriverState::OFFLINE);
  GOOD(b.dev.probe());
  GOOD(b.dev.resetI2cState());
  TEST_ASSERT_TRUE(b.dev.state() == DriverState::OFFLINE);
  TEST_ASSERT_EQUAL_UINT8(5, b.dev.consecutiveFailures());
}

void test_refused_calls_and_probes_do_not_count() {
  Bench b;
  b.begin();
  uint8_t value = 0;
  b.chip().isPowered = false;
  for (unsigned i = 0; i < 4; ++i) EQUAL_CODE(Err::I2C_NACK_ADDR, b.dev.readWiper(value));
  EQUAL_CODE(Err::INVALID_PARAM, b.dev.readRegister(0x01, value));
  EQUAL_CODE(Err::DEVICE_NOT_FOUND, b.dev.probe());
  b.wire.failLater(0, 0, Status::Error(Err::UNSUPPORTED, "refused by the adapter"));
  EQUAL_CODE(Err::UNSUPPORTED, b.dev.readWiper(value));
  TEST_ASSERT_EQUAL_UINT8(4, b.dev.consecutiveFailures());
  TEST_ASSERT_TRUE(b.dev.state() == DriverState::DEGRADED);
  EQUAL_CODE(Err::I2C_NACK_ADDR, b.dev.readWiper(value));
  TEST_ASSERT_TRUE(b.dev.state() == DriverState::OFFLINE);
  for (unsigned i = 0; i < 300; ++i) (void)b.dev.readWiper(value);
  TEST_ASSERT_EQUAL_UINT8(255, b.dev.consecutiveFailures());
  TEST_ASSERT_EQUAL_UINT32(305, b.dev.totalFailures());
}

enum class Proof { Read, Write, Commands, Recover, Snapshot, Job };

// A write that failed after it may have reached the chip: unknown until a read or a complete write of this register.
void test_failed_write_is_unproven_until_read_or_written() {
  for (const bool isTaken : {false, true}) {
    for (const uint8_t reg : {uint8_t{0x00}, uint8_t{0x04}}) {
      for (const Proof proof : {Proof::Read, Proof::Write, Proof::Commands, Proof::Recover, Proof::Snapshot, Proof::Job}) {
        for (const Err code : {Err::I2C_TIMEOUT, Err::I2C_ERROR, Err::I2C_BUS, Err::I2C_NACK_DATA}) {
          Bench b;
          b.begin();
          const uint8_t other = reg == 0x00 ? 0x04 : 0x00;
          GOOD(b.dev.writeRegister(reg, 0xF1));
          b.wire.failLater(0, isTaken ? 2 : 0, Status::Error(code, "failed", 77));
          const Status failed = b.dev.writeRegister(reg, 0xF2);
          EQUAL_CODE(code, failed);
          TEST_ASSERT_EQUAL_INT32(77, failed.detail);
          const size_t sent = b.wire.frames.size();
          TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());
          TEST_ASSERT_TRUE(equal(failed, b.dev.hardwareStateUncertainError()));
          TEST_ASSERT_FALSE(b.trusts(reg));
          TEST_ASSERT_TRUE(b.trusts(other));
          TEST_ASSERT_FALSE(b.dev.getSettings().addressPointerKnown);
          GOOD(b.dev.probe());  // proves nothing and changes nothing
          TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());

          // Steps build on the old wiper, so only they are refused, and only for the wiper.
          const size_t beforeSteps = b.wire.frames.size();
          const Err expected = reg == 0x00 ? Err::STATE_UNKNOWN : Err::OK;
          EQUAL_CODE(expected, b.dev.incrementWiper());
          EQUAL_CODE(expected, b.dev.decrementWiper(65));
          EQUAL_CODE(expected, b.dev.startIncrementWiperJob(2));
          if (b.dev.jobActive()) GOOD(b.dev.pollJob(0, 1));
          EQUAL_CODE(expected, b.dev.startDecrementWiperJob(1));
          if (b.dev.jobActive()) GOOD(b.dev.pollJob(0, 1));
          if (reg == 0x00) TEST_ASSERT_EQUAL_UINT32(beforeSteps, b.wire.frames.size());
          GOOD(b.dev.incrementWiper(0));
          TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());

          uint8_t value = 0;
          RegisterSnapshot snapshot;
          const RegisterCommand command{cmd::Command::WriteData, reg, 0xF3};
          switch (proof) {
            case Proof::Read: GOOD(b.dev.readRegister(reg, value)); break;
            case Proof::Write: GOOD(b.dev.writeRegister(reg, 0xF3)); break;
            case Proof::Commands: GOOD(b.dev.sendCommands(&command, 1)); break;
            case Proof::Recover: GOOD(b.dev.recover()); break;
            case Proof::Snapshot: GOOD(b.dev.readSnapshot(snapshot)); break;
            case Proof::Job: GOOD(b.dev.startRecoverJob()); GOOD(b.dev.pollJob(0, 2)); break;
          }
          TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
          TEST_ASSERT_TRUE(b.dev.hardwareStateUncertainError().ok());
          const SettingsSnapshot after = b.dev.getSettings();
          TEST_ASSERT_TRUE(after.cachedWiperKnown && after.cachedTconKnown);
          TEST_ASSERT_EQUAL_HEX8(b.chip().wiper, after.cachedWiper);
          TEST_ASSERT_EQUAL_HEX8(b.chip().tcon, after.cachedTcon);
          const bool isWritten = proof == Proof::Write || proof == Proof::Commands;
          TEST_ASSERT_EQUAL_HEX8(isWritten ? 0xF3 : isTaken ? 0xF2 : 0xF1, reg == 0x00 ? b.chip().wiper : b.chip().tcon);
          unsigned repeats = 0;
          for (size_t i = sent; i < b.wire.frames.size(); ++i) repeats += b.wire.frames[i].sent == Bytes{static_cast<uint8_t>(reg << 4), 0xF2};
          TEST_ASSERT_EQUAL_UINT32(0, repeats);
          GOOD(b.dev.incrementWiper());
        }
      }
    }
  }
}

// Proven "nothing was sent": everything stays known.
void test_write_that_was_not_sent_changes_no_knowledge() {
  for (const Err code : {Err::INVALID_PARAM, Err::UNSUPPORTED, Err::NOT_INITIALIZED, Err::INVALID_CONFIG, Err::BUSY, Err::I2C_NACK_ADDR}) {
    Bench b;
    b.begin();
    GOOD(b.dev.writeWiper(0x21));
    const SettingsSnapshot before = b.dev.getSettings();
    b.wire.failLater(0, 0, Status::Error(code, "not sent"));
    EQUAL_CODE(code, b.dev.writeWiper(0x22));
    b.wire.failLater(0, 0, Status::Error(code, "not sent"));
    EQUAL_CODE(code, b.dev.incrementWiper());
    const SettingsSnapshot after = b.dev.getSettings();
    TEST_ASSERT_EQUAL(code != Err::I2C_NACK_ADDR, equal(before, after));  // only the NACK is a failed transfer
    TEST_ASSERT_FALSE(after.hardwareStateUncertain);
    TEST_ASSERT_TRUE(after.cachedWiperKnown && after.addressPointerKnown);
    TEST_ASSERT_EQUAL_HEX8(0x21, after.cachedWiper);
    TEST_ASSERT_EQUAL_HEX8(before.addressPointer, after.addressPointer);
  }
}

Driver* watched = nullptr;
SettingsSnapshot inFlight;

// Whatever ends the call, the register counts as unproven while the write is on its way.
void test_state_is_marked_before_the_write_goes_out() {
  const struct { bool wiper, tcon; Status (*call)(Driver&); } calls[] = {
      {true, false, [](Driver& d) { return d.writeWiper(0x11); }},
      {false, true, [](Driver& d) { return d.writeTcon(0xF1); }},
      {true, false, [](Driver& d) { return d.incrementWiper(); }},
      {true, false, [](Driver& d) { const RegisterCommand c; return d.sendCommands(&c, 1); }},
      {true, true, [](Driver& d) { const RegisterCommand c[] = {{}, {cmd::Command::WriteData, 0x04, 0xF1}}; return d.sendCommands(c, 2); }},
      {true, false, [](Driver& d) { return d.generalCallIncrementWiper(); }},
      {false, true, [](Driver& d) { return d.generalCallWriteTcon(0xF0); }},
  };
  for (const auto& row : calls) {
    Bench b;
    b.begin();
    watched = &b.dev;
    inFlight = SettingsSnapshot{};
    b.wire.during = [] { inFlight = watched->getSettings(); };
    GOOD(row.call(b.dev));
    TEST_ASSERT_TRUE(inFlight.hardwareStateUncertain && !inFlight.hardwareStateUncertainError.ok());
    TEST_ASSERT_EQUAL(row.wiper, !inFlight.cachedWiperKnown);
    TEST_ASSERT_EQUAL(row.tcon, !inFlight.cachedTconKnown);
    TEST_ASSERT_FALSE(inFlight.addressPointerKnown);
    TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
  }
}

void test_invalidate_device_state_sends_nothing_and_ends_the_trust() {
  Bench b;
  EQUAL_CODE(Err::NOT_INITIALIZED, b.dev.invalidateDeviceState());
  b.begin();
  GOOD(b.dev.writeWiper(0x20));
  GOOD(b.dev.writeTcon(0xF0));
  GOOD(b.dev.startReadSnapshotJob());
  const SettingsSnapshot busy = b.dev.getSettings();
  EQUAL_CODE(Err::BUSY, b.dev.invalidateDeviceState());
  TEST_ASSERT_TRUE(equal(busy, b.dev.getSettings()));
  TEST_ASSERT_TRUE(b.dev.jobActive());
  GOOD(b.dev.pollJob(0, 2));

  b.chip().restart();
  const size_t sent = b.wire.frames.size();
  GOOD(b.dev.invalidateDeviceState());
  TEST_ASSERT_EQUAL_UINT32(sent, b.wire.frames.size());
  TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());
  EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.hardwareStateUncertainError());
  TEST_ASSERT_FALSE(b.trusts(0x00) || b.trusts(0x04) || b.dev.getSettings().addressPointerKnown);
  TEST_ASSERT_TRUE(b.dev.state() == DriverState::READY);
  EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.incrementWiper());
  uint8_t value = 0;
  b.wire.highByte = 0x01;
  EQUAL_CODE(Err::REGISTER_MISMATCH, b.dev.readWiper(value));
  EQUAL_CODE(Err::REGISTER_MISMATCH, b.dev.probe());
  EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.hardwareStateUncertainError());  // the first reason stays
  b.wire.highByte = 0x00;
  GOOD(b.dev.readWiper(value));
  TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());  // TCON is still open
  GOOD(b.dev.incrementWiper());
  GOOD(b.dev.recover());
  TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
  for (size_t i = sent; i < b.wire.frames.size(); ++i) {  // recover() brings no old value back
    TEST_ASSERT_TRUE(b.wire.frames[i].asked == 2 || b.wire.frames[i].sent == Bytes{0x04});
  }
  TEST_ASSERT_EQUAL_HEX8(0x80, b.chip().wiper);
  TEST_ASSERT_EQUAL_HEX8(0xFF, b.chip().tcon);
}

// The chip alone restarts. Nothing reports it, so the cached values are history until a read differs.
void test_one_different_read_ends_the_trust_in_both_registers() {
  for (const bool isEightBit : {false, true}) {
    for (const bool wiperFirst : {false, true}) {
      Bench b(isEightBit);
      b.begin();
      GOOD(b.dev.writeWiper(0x12));
      GOOD(b.dev.writeTcon(0xF2));
      b.chip().restart();
      TEST_ASSERT_TRUE(b.trusts(0x00) && b.trusts(0x04));  // the driver cannot know yet

      uint8_t value = 0;
      GOOD(wiperFirst ? b.dev.readWiper(value) : b.dev.readTcon(value));
      TEST_ASSERT_EQUAL_HEX8(wiperFirst ? (isEightBit ? 0x7F : 0x3F) : 0xFF, value);
      TEST_ASSERT_TRUE(b.trusts(wiperFirst ? 0x00 : 0x04));
      TEST_ASSERT_FALSE(b.trusts(wiperFirst ? 0x04 : 0x00));
      TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());
      EQUAL_CODE(Err::REGISTER_MISMATCH, b.dev.hardwareStateUncertainError());
      EQUAL_CODE(wiperFirst ? Err::OK : Err::STATE_UNKNOWN, b.dev.incrementWiper());
      GOOD(wiperFirst ? b.dev.readTcon(value) : b.dev.readWiper(value));
      TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
      TEST_ASSERT_TRUE(b.trusts(0x00) && b.trusts(0x04));
    }
  }
}

// One call that reads both registers proves both. Only if the wiper agrees and TCON does not, the chip can have restarted
// between the two reads, and the wiper stays unproven until the next one.
void test_full_readback_after_a_restart_proves_both_registers() {
  enum class Case { Before, BeforeSameWiper, Between };
  static Bench* bench = nullptr;
  for (const Case moment : {Case::Before, Case::BeforeSameWiper, Case::Between}) {
    for (const int way : {0, 1, 2, 3}) {
      Bench b;
      bench = &b;
      b.begin();
      GOOD(b.dev.writeWiper(moment == Case::BeforeSameWiper ? 0x7F : 0x12));
      GOOD(b.dev.writeTcon(0xF2));
      if (moment == Case::Between) b.wire.during = [] { if (bench->wire.frames.size() == 2) bench->chip().restart(); };
      else b.chip().restart();
      b.wire.frames.clear();
      RegisterSnapshot registers;
      if (way == 0) GOOD(b.dev.recover());
      if (way == 1) GOOD(b.dev.readSnapshot(registers));
      if (way == 2) GOOD(b.dev.startRecoverJob());
      if (way == 3) GOOD(b.dev.startReadSnapshotJob());
      if (way >= 2) GOOD(b.dev.pollJob(0, 2));
      TEST_ASSERT_EQUAL_UINT32(2, b.wire.frames.size());
      b.expectFrame(0, 0x3C, {0x0C}, 2);
      b.expectFrame(1, 0x3C, {0x4C}, 2);
      TEST_ASSERT_TRUE(b.trusts(0x04));
      TEST_ASSERT_EQUAL(moment == Case::Before, b.trusts(0x00));
      TEST_ASSERT_EQUAL(moment != Case::Before, b.dev.hardwareStateUncertain());
      TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DriverState::READY), static_cast<uint8_t>(b.dev.state()));
      GOOD(b.dev.recover());
      const SettingsSnapshot s = b.dev.getSettings();
      TEST_ASSERT_TRUE(s.cachedWiperKnown && s.cachedTconKnown);
      TEST_ASSERT_EQUAL_HEX8(0x7F, s.cachedWiper);
      TEST_ASSERT_EQUAL_HEX8(0xFF, s.cachedTcon);
      TEST_ASSERT_FALSE(s.hardwareStateUncertain);
    }
  }
}

void test_read_that_agrees_proves_only_its_own_register() {
  Bench b;
  b.begin();
  GOOD(b.dev.writeTcon(0xF2));
  b.chip().restart();  // the wiper was at half scale before, so it agrees
  uint8_t value = 0;
  GOOD(b.dev.readWiper(value));
  TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
  TEST_ASSERT_EQUAL_HEX8(0xF2, b.dev.getSettings().cachedTcon);  // the gap that the header names
  GOOD(b.dev.invalidateDeviceState());
  GOOD(b.dev.readWiper(value));
  TEST_ASSERT_FALSE(b.trusts(0x04));
}

// A probe counts nowhere and proves nothing, but what it sees of a restart is not lost.
void test_probe_marks_a_difference_and_proves_nothing() {
  for (const bool isEightBit : {false, true}) {
    for (const bool isMalformed : {false, true}) {
      Bench b(isEightBit);
      b.begin();
      GOOD(b.dev.writeWiper(0x12));
      GOOD(b.dev.writeTcon(0xF2));
      GOOD(b.dev.probe());  // agrees
      TEST_ASSERT_TRUE(b.trusts(0x00) && b.trusts(0x04));
      if (isMalformed) b.wire.highByte = 0x01;
      else b.chip().restart();
      const SettingsSnapshot before = b.dev.getSettings();
      for (int i = 0; i < 2; ++i) EQUAL_CODE(isMalformed ? Err::REGISTER_MISMATCH : Err::OK, b.dev.probe());
      const SettingsSnapshot after = b.dev.getSettings();
      TEST_ASSERT_TRUE(after.hardwareStateUncertain);
      EQUAL_CODE(Err::REGISTER_MISMATCH, after.hardwareStateUncertainError);
      TEST_ASSERT_FALSE(after.cachedWiperKnown || after.cachedTconKnown);
      TEST_ASSERT_TRUE(after.state == DriverState::READY && after.totalSuccess == before.totalSuccess && after.totalFailures == 0);
      EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.incrementWiper());
    }
  }
}

// An answer that is not valid for the register is no value, but it does not agree with the known one either.
void test_malformed_answer_ends_the_trust() {
  Bench b(false);
  for (const int fault : {0, 1, 2}) {
    b.chip().restart();
    b.wire.highByte = 0x00;
    b.begin();
    uint8_t value = 0xA5;
    if (fault == 0) b.wire.highByte = 0x01;
    if (fault == 1) b.chip().wiper = 0x80;
    if (fault == 2) b.chip().tcon = 0x0F;
    EQUAL_CODE(Err::REGISTER_MISMATCH, fault == 2 ? b.dev.readTcon(value) : b.dev.readWiper(value));
    TEST_ASSERT_EQUAL_HEX8(0xA5, value);
    TEST_ASSERT_FALSE(b.trusts(0x00) || b.trusts(0x04));
    EQUAL_CODE(Err::REGISTER_MISMATCH, b.dev.hardwareStateUncertainError());
    EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.incrementWiper());
  }
}

// The pointer goes back to the wiper with the restart. The answer is then no TCON value.
void test_last_address_read_after_a_restart_is_not_taken_as_tcon() {
  for (const bool isEightBit : {false, true}) {
    Bench b(isEightBit);
    b.begin();
    GOOD(b.dev.writeTcon(0xF2));
    b.chip().restart();
    uint8_t value = 0xA5;
    EQUAL_CODE(Err::REGISTER_MISMATCH, b.dev.readLastAddress(value));
    TEST_ASSERT_EQUAL_HEX8(0xA5, value);
    const SettingsSnapshot s = b.dev.getSettings();
    TEST_ASSERT_FALSE(s.addressPointerKnown || s.cachedTconKnown || s.cachedWiperKnown);
    GOOD(b.dev.readLastAddress(value));  // now without a claim about the register
    TEST_ASSERT_EQUAL_HEX8(b.chip().wiper, value);
    TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());
  }
}

void test_step_prediction_and_pointer() {
  Bench b;
  b.config.busReset = [](void*) { return Status::Ok(); };
  b.begin();
  GOOD(b.dev.resetI2cState());  // the pointer is unknown
  GOOD(b.dev.incrementWiper(3));
  TEST_ASSERT_EQUAL_HEX8(0x82, b.dev.getSettings().cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(0x00, b.dev.getSettings().addressPointer);
  TEST_ASSERT_TRUE(b.dev.getSettings().addressPointerKnown);
  GOOD(b.dev.resetI2cState());
  GOOD(b.dev.writeTcon(0xFB));
  TEST_ASSERT_EQUAL_HEX8(0x04, b.dev.getSettings().addressPointer);
  TEST_ASSERT_TRUE(b.dev.getSettings().addressPointerKnown);
  GOOD(b.dev.generalCallWriteWiper(0x10));
  TEST_ASSERT_FALSE(b.trusts(0x00));
  TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
  GOOD(b.dev.incrementWiper());  // unknown to the driver, but no failed write: not refused
  TEST_ASSERT_FALSE(b.trusts(0x00));
  TEST_ASSERT_EQUAL_HEX8(0x11, b.chip().wiper);
}

// None, some or all steps are done. The driver says "unknown" and sends nothing again.
void test_partly_done_steps_are_unknown_and_not_repeated() {
  for (const size_t done : {size_t{0}, size_t{1}, size_t{40}, size_t{64}}) {
    Bench b;
    b.begin();
    GOOD(b.dev.writeWiper(0x00));
    b.wire.frames.clear();
    b.wire.failLater(1, done, TIMED_OUT);
    EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.incrementWiper(200));
    TEST_ASSERT_EQUAL_UINT32(2, b.wire.frames.size());
    TEST_ASSERT_EQUAL_UINT8(64 + done, b.chip().wiper);
    TEST_ASSERT_FALSE(b.trusts(0x00));
    EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.incrementWiper(136));
    uint8_t value = 0;
    GOOD(b.dev.readWiper(value));
    TEST_ASSERT_EQUAL_UINT8(64 + done, value);
  }
}

void test_restore_defaults_stops_after_a_failed_wiper_write() {
  Bench b;
  b.begin();
  GOOD(b.dev.writeWiper(0x05));
  GOOD(b.dev.writeTcon(0xF0));
  b.wire.frames.clear();
  b.wire.failLater(0, 0, TIMED_OUT);
  EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.restorePowerOnDefaults());
  TEST_ASSERT_EQUAL_UINT32(1, b.wire.frames.size());
  TEST_ASSERT_EQUAL_HEX8(0xF0, b.chip().tcon);  // the terminals stay open
  GOOD(b.dev.restorePowerOnDefaults());
  b.expectFrame(1, 0x3C, {0x00, 0x7F});
  b.expectFrame(2, 0x3C, {0x40, 0xFF});
}

void test_commands_in_one_transfer() {
  Bench b;
  b.begin();
  const RegisterCommand mixed[] = {
      {cmd::Command::Increment, 0x00, 0}, {cmd::Command::Decrement, 0x00, 0}, {cmd::Command::WriteData, 0x00, 0x22}, {cmd::Command::WriteData, 0x04, 0x07}};
  GOOD(b.dev.sendCommands(mixed, 4));
  TEST_ASSERT_EQUAL_UINT32(1, b.wire.frames.size());
  b.expectFrame(0, 0x3C, {0x04, 0x08, 0x00, 0x22, 0x40, 0xF7});
  TEST_ASSERT_EQUAL_HEX8(0x22, b.chip().wiper);
  TEST_ASSERT_EQUAL_HEX8(0xF7, b.chip().tcon);
  SettingsSnapshot s = b.dev.getSettings();
  TEST_ASSERT_TRUE(s.cachedWiperKnown && s.cachedTconKnown && s.addressPointerKnown);
  TEST_ASSERT_EQUAL_HEX8(0x22, s.cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(0xF7, s.cachedTcon);
  TEST_ASSERT_EQUAL_HEX8(0x04, s.addressPointer);

  const RegisterCommand writes[] = {{cmd::Command::WriteData, 0x00, 0x22}, {cmd::Command::WriteData, 0x04, 0xF7}, {cmd::Command::WriteData, 0x00, 0x33}, {cmd::Command::Increment, 0x00, 0}};
  GOOD(b.dev.sendCommands(writes, 4));
  b.expectFrame(1, 0x3C, {0x00, 0x22, 0x40, 0xF7, 0x00, 0x33, 0x04});
  TEST_ASSERT_EQUAL_HEX8(0x34, b.dev.getSettings().cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(0x00, b.dev.getSettings().addressPointer);

  // With an unproven wiper a step is refused, until the group itself has written the wiper.
  GOOD(b.dev.invalidateDeviceState());
  const size_t sent = b.wire.frames.size();
  EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.sendCommands(mixed, 1));
  EQUAL_CODE(Err::STATE_UNKNOWN, b.dev.sendCommands(mixed, 4));
  TEST_ASSERT_EQUAL_UINT32(sent, b.wire.frames.size());
  GOOD(b.dev.sendCommands(writes, 4));
  TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
  TEST_ASSERT_TRUE(b.dev.getSettings().addressPointerKnown);

  // The callback of an application can fill its array for the next group while this one goes out.
  static RegisterCommand reused[] = {{cmd::Command::WriteData, 0x04, 0xF2}, {cmd::Command::WriteData, 0x00, 0xFE}};
  b.wire.during = [] { reused[1] = {cmd::Command::WriteData, 0x04, 0xFF}; };
  GOOD(b.dev.sendCommands(reused, 2));
  s = b.dev.getSettings();
  TEST_ASSERT_EQUAL_HEX8(0xFE, s.cachedWiper);
  TEST_ASSERT_EQUAL_HEX8(0xF2, s.cachedTcon);
  TEST_ASSERT_EQUAL_HEX8(0x00, s.addressPointer);
}

void test_commands_are_checked_before_the_transfer() {
  Bench b(false);
  b.begin();
  const SettingsSnapshot before = b.dev.getSettings();
  const RegisterCommand good{cmd::Command::WriteData, 0x00, 0x7F};
  const RegisterCommand bad[] = {{cmd::Command::WriteData, 0x00, 0x80}, {cmd::Command::ReadData, 0x00, 0},  {cmd::Command::WriteData, 0x01, 0},
                                 {cmd::Command::Increment, 0x04, 0},    {cmd::Command::Decrement, 0x04, 0}, {cmd::Command::ReadData, 0x04, 0},
                                 {static_cast<cmd::Command>(4), 0x00, 0}};
  for (const RegisterCommand& c : bad) {
    const RegisterCommand group[] = {good, c, good};
    const Status st = b.dev.sendCommands(group, 3);
    EQUAL_CODE(Err::INVALID_PARAM, st);
    TEST_ASSERT_EQUAL_INT32(1, st.detail);
  }
  EQUAL_CODE(Err::INVALID_PARAM, b.dev.sendCommands(nullptr, 1));
  EQUAL_CODE(Err::INVALID_PARAM, b.dev.sendCommands(&good, 0));
  TEST_ASSERT_TRUE(b.wire.frames.empty());
  TEST_ASSERT_TRUE(equal(before, b.dev.getSettings()));

  std::vector<RegisterCommand> many(32, good);  // 64 bytes
  GOOD(b.dev.sendCommands(many.data(), many.size()));
  TEST_ASSERT_EQUAL_UINT32(64, b.wire.frames[0].sent.size());
  many.push_back({cmd::Command::Increment, 0x00, 0});
  Status st = b.dev.sendCommands(many.data(), many.size());
  EQUAL_CODE(Err::INVALID_PARAM, st);
  TEST_ASSERT_EQUAL_INT32(32, st.detail);
  many.assign(63, {cmd::Command::Increment, 0x00, 0});
  many.push_back(good);
  st = b.dev.sendCommands(many.data(), many.size());
  EQUAL_CODE(Err::INVALID_PARAM, st);
  TEST_ASSERT_EQUAL_INT32(63, st.detail);
  TEST_ASSERT_EQUAL_UINT32(1, b.wire.frames.size());
}

// Each command works at its own acknowledge. The transfer does not tell how many were done.
void test_commands_cut_off_at_each_byte() {
  const RegisterCommand group[] = {{cmd::Command::Increment, 0x00, 0}, {cmd::Command::WriteData, 0x00, 0x22}, {cmd::Command::WriteData, 0x04, 0xF7}};
  const struct { uint8_t wiper, tcon; } after[] = {{0x7F, 0xFF}, {0x80, 0xFF}, {0x80, 0xFF}, {0x22, 0xFF}, {0x22, 0xFF}, {0x22, 0xF7}};
  for (size_t bytes = 0; bytes <= 5; ++bytes) {
    Bench b;
    b.begin();
    b.wire.failLater(0, bytes, TIMED_OUT);
    EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.sendCommands(group, 3));
    TEST_ASSERT_EQUAL_UINT32(1, b.wire.frames.size());
    TEST_ASSERT_EQUAL_HEX8(after[bytes].wiper, b.chip().wiper);
    TEST_ASSERT_EQUAL_HEX8(after[bytes].tcon, b.chip().tcon);
    TEST_ASSERT_FALSE(b.trusts(0x00) || b.trusts(0x04));
    b.wire.failLater(0, 0, TIMED_OUT);
    EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.recover());
    TEST_ASSERT_FALSE(b.trusts(0x00) || b.trusts(0x04));
    GOOD(b.dev.recover());
    TEST_ASSERT_EQUAL_HEX8(b.chip().wiper, b.dev.getSettings().cachedWiper);
    TEST_ASSERT_EQUAL_HEX8(b.chip().tcon, b.dev.getSettings().cachedTcon);
  }
  Bench b;  // a group for one register leaves the other one alone
  b.begin();
  b.wire.failLater(0, 0, TIMED_OUT);
  EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.sendCommands(group, 2));
  TEST_ASSERT_TRUE(!b.trusts(0x00) && b.trusts(0x04));
}

void test_continuous_read() {
  Bench b(false);
  b.begin();
  uint8_t values[33];
  for (const uint8_t reg : {uint8_t{0x00}, uint8_t{0x04}}) {
    for (const size_t count : {size_t{1}, size_t{3}, size_t{32}}) {
      b.wire.frames.clear();
      std::fill(std::begin(values), std::end(values), uint8_t{0xA5});
      GOOD(b.dev.readContinuous(reg, values, count));
      b.expectFrame(0, 0x3C, {static_cast<uint8_t>(reg == 0x00 ? 0x0C : 0x4C)}, 2 * count);
      TEST_ASSERT_EQUAL_UINT32(1, b.wire.frames.size());
      for (size_t i = 0; i < count; ++i) TEST_ASSERT_EQUAL_HEX8(reg == 0x00 ? 0x3F : 0xFF, values[i]);
      TEST_ASSERT_EQUAL_HEX8(0xA5, values[count]);
      TEST_ASSERT_EQUAL_HEX8(reg, b.dev.getSettings().addressPointer);
    }
  }
  b.wire.frames.clear();
  std::fill(std::begin(values), std::end(values), uint8_t{0xA5});
  EQUAL_CODE(Err::INVALID_PARAM, b.dev.readContinuous(0x01, values, 1));
  EQUAL_CODE(Err::INVALID_PARAM, b.dev.readContinuous(0x00, values, 0));
  EQUAL_CODE(Err::INVALID_PARAM, b.dev.readContinuous(0x00, values, 33));
  EQUAL_CODE(Err::INVALID_PARAM, b.dev.readContinuous(0x00, nullptr, 1));
  TEST_ASSERT_TRUE(b.wire.frames.empty());
  b.wire.failLater(0, 1, TIMED_OUT);
  EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.readContinuous(0x00, values, 3));
  TEST_ASSERT_FALSE(b.dev.getSettings().addressPointerKnown);
  TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());  // a read changes nothing in the chip
  b.chip().wiper = 0x80;  // not a code of this chip
  EQUAL_CODE(Err::REGISTER_MISMATCH, b.dev.readContinuous(0x00, values, 3));
  TEST_ASSERT_TRUE(b.dev.hardwareStateUncertain());
  for (const uint8_t value : values) TEST_ASSERT_EQUAL_HEX8(0xA5, value);

  // Each value has its own place, and the last one is the newest.
  b.config.i2cWriteRead = [](uint8_t address, const uint8_t* tx, size_t txSize, uint8_t* rx, size_t rxSize, uint32_t limit, void* user) {
    const Status st = FakeWire::writeRead(address, tx, txSize, rx, rxSize, limit, user);
    if (rxSize == 6) for (uint8_t i = 0; i < 3; ++i) rx[2 * i + 1] = (tx[0] == 0x0C ? 0x21 : 0xF1) + i;
    return st;
  };
  for (const uint8_t reg : {uint8_t{0x00}, uint8_t{0x04}}) {
    b.chip().restart();
    b.begin();
    GOOD(b.dev.readContinuous(reg, values, 3));
    const uint8_t first = reg == 0x00 ? 0x21 : 0xF1;
    for (uint8_t i = 0; i < 3; ++i) TEST_ASSERT_EQUAL_HEX8(first + i, values[i]);
    const SettingsSnapshot s = b.dev.getSettings();
    TEST_ASSERT_EQUAL_HEX8(first + 2, reg == 0x00 ? s.cachedWiper : s.cachedTcon);
    TEST_ASSERT_TRUE(b.trusts(reg) && !b.trusts(reg ^ 0x04));
  }
  std::fill(std::begin(values), std::end(values), uint8_t{0xA5});

  // Only the second value is wrong.
  b.config.i2cWriteRead = [](uint8_t address, const uint8_t* tx, size_t txSize, uint8_t* rx, size_t rxSize, uint32_t limit, void* user) {
    const Status st = FakeWire::writeRead(address, tx, txSize, rx, rxSize, limit, user);
    if (rxSize == 6) rx[2] = 0x01;
    return st;
  };
  b.chip().restart();
  b.begin();
  EQUAL_CODE(Err::REGISTER_MISMATCH, b.dev.readContinuous(0x00, values, 3));
  for (const uint8_t value : values) TEST_ASSERT_EQUAL_HEX8(0xA5, value);
}

// A refused call leaves outputs, counters, knowledge and the running job as they were.
void test_refused_calls_change_nothing() {
  Bench b(false);
  const auto refuseAll = [&](Err expected, bool inJob) {
    uint8_t value = 0xA5, values[2] = {0xA5, 0xA5};
    float fraction = -3.0f;
    bool isOn = true;
    TerminalMode mode = TerminalMode::Custom;
    TerminalStatus status;
    status.mode = TerminalMode::Custom;
    RegisterSnapshot snapshot{0xA5, 0x5A};
    const RegisterCommand command;
    const SettingsSnapshot before = b.dev.getSettings();
    const JobSnapshot job = b.dev.getJobSnapshot();
    const size_t sent = b.wire.frames.size();
    const Status results[] = {
        b.dev.readWiper(value), b.dev.readTcon(value), b.dev.readRegister(0x04, value), b.dev.readLastAddress(value),
        b.dev.readContinuous(0x00, values, 2), b.dev.readWiperFraction(fraction), b.dev.getTerminalEnabled(Terminal::A, isOn),
        b.dev.getSoftwareShutdown(isOn), b.dev.getTerminalMode(mode), b.dev.readTerminalStatus(status), b.dev.readSnapshot(snapshot),
        b.dev.writeWiper(0x01), b.dev.writeTcon(0xF0), b.dev.writeRegister(0x00, 0x01), b.dev.sendCommands(&command, 1),
        b.dev.writeWiperFraction(0.5f), b.dev.incrementWiper(), b.dev.decrementWiper(), b.dev.incrementWiper(0), b.dev.setTerminalEnabled(Terminal::A, false),
        b.dev.setSoftwareShutdown(true), b.dev.setTerminalMode(TerminalMode::Shutdown), b.dev.restorePowerOnDefaults(), b.dev.resetToDefaults(),
        b.dev.generalCallWriteWiper(0x01), b.dev.generalCallWriteTcon(0xF0), b.dev.generalCallIncrementWiper(), b.dev.generalCallDecrementWiper(),
        b.dev.startSetWiperJob(0x01), b.dev.startReadSnapshotJob(), b.dev.startSetTerminalJob(Terminal::A, false), b.dev.startIncrementWiperJob(1),
        b.dev.startDecrementWiperJob(1), b.dev.startRecoverJob(), b.dev.recover(), b.dev.probe(), b.dev.resetI2cState(), b.dev.invalidateDeviceState()};
    for (const Status& st : results) EQUAL_CODE(expected, st);
    TEST_ASSERT_EQUAL_UINT32(sent, b.wire.frames.size());
    TEST_ASSERT_TRUE(equal(before, b.dev.getSettings()));
    TEST_ASSERT_TRUE(value == 0xA5 && values[0] == 0xA5 && values[1] == 0xA5 && fraction == -3.0f && isOn);
    TEST_ASSERT_TRUE(mode == TerminalMode::Custom && status.mode == TerminalMode::Custom && snapshot.wiper == 0xA5 && snapshot.tcon == 0x5A);
    const JobSnapshot after = b.dev.getJobSnapshot();
    TEST_ASSERT_TRUE(after.type == job.type && after.active == inJob && equal(after.status, job.status) &&
                     after.instructionsCompleted == job.instructionsCompleted && after.instructionsPlanned == job.instructionsPlanned);
  };
  refuseAll(Err::NOT_INITIALIZED, false);
  b.begin();
  GOOD(b.dev.startReadSnapshotJob());
  EQUAL_CODE(Err::IN_PROGRESS, b.dev.pollJob(0, 1));
  refuseAll(Err::BUSY, true);
  GOOD(b.dev.pollJob(0, 1));
  TEST_ASSERT_TRUE(b.dev.getJobSnapshot().registersValid);

  const SettingsSnapshot before = b.dev.getSettings();
  const size_t sent = b.wire.frames.size();
  const auto noTerminal = static_cast<Terminal>(9);
  bool isOn = true;
  const Status results[] = {b.dev.writeWiper(0x80),
                            b.dev.writeRegister(0x00, 0x80),
                            b.dev.writeWiperFraction(1.01f),
                            b.dev.writeWiperFraction(-0.01f),
                            b.dev.setTerminalEnabled(noTerminal, true),
                            b.dev.getTerminalEnabled(noTerminal, isOn),
                            b.dev.setTerminalMode(TerminalMode::Custom),
                            b.dev.startSetWiperJob(0x80),
                            b.dev.startSetTerminalJob(noTerminal, true),
                            b.dev.generalCallWriteWiper(0x80)};
  for (const Status& st : results) EQUAL_CODE(Err::INVALID_PARAM, st);
  TEST_ASSERT_EQUAL_UINT32(sent, b.wire.frames.size());
  TEST_ASSERT_TRUE(equal(before, b.dev.getSettings()));
}

void test_bind_state_ends_with_the_session() {
  Bench b;
  b.begin();
  b.wire.failLater(0, 2, TIMED_OUT);
  EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.writeTcon(0xF0));
  b.wire.frames.clear();
  b.dev.end();
  TEST_ASSERT_TRUE(b.wire.frames.empty());
  TEST_ASSERT_EQUAL_HEX8(0xF0, b.chip().tcon);
  TEST_ASSERT_FALSE(b.dev.hardwareStateUncertain());
  TEST_ASSERT_TRUE(b.dev.hardwareStateUncertainError().ok() && b.dev.lastError().ok());
  GOOD(b.dev.begin(b.config));  // reads, changes no output
  TEST_ASSERT_EQUAL_HEX8(0xF0, b.chip().tcon);
  for (const FakeWire::Frame& frame : b.wire.frames) TEST_ASSERT_EQUAL_UINT32(2, frame.asked);
  b.wire.clock = 2500;
  uint8_t value = 0;
  GOOD(b.dev.readWiper(value));
  TEST_ASSERT_EQUAL_UINT32(2500, b.dev.lastOkMs());
  b.wire.clock = 2600;
  b.wire.failLater(0, 0, TIMED_OUT);
  EQUAL_CODE(Err::I2C_TIMEOUT, b.dev.readWiper(value));
  TEST_ASSERT_TRUE(equal(TIMED_OUT, b.dev.lastError()));
  TEST_ASSERT_EQUAL_UINT32(2600, b.dev.lastErrorMs());
  TEST_ASSERT_EQUAL_UINT32(2500, b.dev.lastOkMs());
}

// Random calls, faults at any byte and restarts of the chip. What the driver calls known is what the chip holds, unless
// the chip restarted after the last proof of this register.
void test_random_calls_never_give_a_false_proof() {
  std::mt19937 random(20261231);
  const auto pick = [&](unsigned n) { return static_cast<unsigned>(random() % n); };
  unsigned restarts = 0, faults = 0, refused = 0, unprovenSeen = 0;
  for (unsigned run = 0; run < 400; ++run) {
    const bool isEightBit = pick(2);
    Bench b(isEightBit);
    b.config.offlineThreshold = static_cast<uint8_t>(pick(4));
    b.begin();
    bool wiperOpen = false, tconOpen = false;  // restarted after the last proof
    for (unsigned step = 0; step < 60; ++step) {
      if (pick(12) == 0) {
        b.chip().restart();
        wiperOpen = tconOpen = true;
        ++restarts;
      }
      if (pick(5) == 0) {
        b.wire.failLater(pick(3), pick(8), Status::Error(pick(2) ? Err::I2C_TIMEOUT : Err::I2C_ERROR, "random"));
        ++faults;
      }
      const uint8_t wiperBefore = b.chip().wiper;
      const bool wasUnprovenWiper = b.dev.hardwareStateUncertain() && !b.trusts(0x00);
      const size_t sent = b.wire.frames.size();
      const uint8_t code = static_cast<uint8_t>(pick(isEightBit ? 256 : 128));
      uint8_t value = 0, values[4];
      RegisterSnapshot snapshot;
      Status st;
      bool readsWiper = false, readsTcon = false, writesWiper = false, writesTcon = false;
      const RegisterCommand group[] = {{cmd::Command::Increment, 0x00, 0}, {cmd::Command::WriteData, static_cast<uint8_t>(pick(2) * 4), code}, {cmd::Command::Decrement, 0x00, 0}};
      switch (pick(16)) {
        case 0: st = b.dev.readWiper(value); readsWiper = true; break;
        case 1: st = b.dev.readTcon(value); readsTcon = true; break;
        case 2: st = b.dev.recover(); readsWiper = readsTcon = true; break;
        case 3: st = b.dev.readSnapshot(snapshot); readsWiper = readsTcon = true; break;
        case 4: st = b.dev.writeWiper(code); writesWiper = true; break;
        case 5: st = b.dev.writeTcon(code); writesTcon = true; break;
        case 6: st = b.dev.incrementWiper(static_cast<uint8_t>(pick(200))); break;
        case 7: st = b.dev.decrementWiper(static_cast<uint8_t>(pick(200))); break;
        case 8: st = b.dev.sendCommands(group, 3); (group[1].reg ? writesTcon : writesWiper) = true; break;
        case 9: st = b.dev.readContinuous(0x00, values, 2); readsWiper = true; break;
        case 10: st = b.dev.readLastAddress(value); break;
        case 11: st = b.dev.setTerminalEnabled(Terminal::B, pick(2)); readsTcon = true; break;
        case 12: st = b.dev.restorePowerOnDefaults(); writesWiper = writesTcon = true; break;
        case 13: st = pick(2) ? b.dev.generalCallWriteTcon(code) : b.dev.generalCallIncrementWiper(); break;
        case 14: st = b.dev.startRecoverJob(); while (st.ok() && b.dev.jobActive()) st = b.dev.pollJob(0, 1).inProgress() ? Status::Ok() : b.dev.getJobSnapshot().status; readsWiper = readsTcon = true; break;
        default: st = b.dev.invalidateDeviceState(); break;
      }
      if (st.code == Err::STATE_UNKNOWN) {
        ++refused;
        TEST_ASSERT_TRUE(wasUnprovenWiper);
        TEST_ASSERT_EQUAL_UINT32(sent, b.wire.frames.size());
        TEST_ASSERT_EQUAL_HEX8(wiperBefore, b.chip().wiper);
      }
      if (st.ok() && (readsWiper || writesWiper)) wiperOpen = false;
      if (st.ok() && (readsTcon || writesTcon)) tconOpen = false;
      const SettingsSnapshot s = b.dev.getSettings();
      if (s.cachedWiperKnown && !wiperOpen) TEST_ASSERT_EQUAL_HEX8(b.chip().wiper, s.cachedWiper);
      if (s.cachedTconKnown && !tconOpen) TEST_ASSERT_EQUAL_HEX8(b.chip().tcon, s.cachedTcon);
      if (s.addressPointerKnown && !wiperOpen && !tconOpen) TEST_ASSERT_EQUAL_HEX8(b.chip().pointer, s.addressPointer);
      TEST_ASSERT_TRUE(s.hardwareStateUncertain == !s.hardwareStateUncertainError.ok());
      if (s.hardwareStateUncertain) TEST_ASSERT_FALSE(s.cachedWiperKnown && s.cachedTconKnown);
      unprovenSeen += s.hardwareStateUncertain;
      TEST_ASSERT_TRUE((s.state == DriverState::OFFLINE) == (s.consecutiveFailures >= b.dev.getConfig().offlineThreshold));
    }
    b.wire.fault.transfer = 0;
    GOOD(b.dev.recover());
    GOOD(b.dev.recover());  // the first one can find a sign of a restart
    const SettingsSnapshot s = b.dev.getSettings();
    TEST_ASSERT_TRUE(s.cachedWiperKnown && s.cachedTconKnown && !s.hardwareStateUncertain);
    TEST_ASSERT_TRUE(s.cachedWiper == b.chip().wiper && s.cachedTcon == b.chip().tcon && s.state == DriverState::READY);
  }
  TEST_ASSERT_TRUE(restarts > 1000 && faults > 2000 && refused > 50 && unprovenSeen > 1000);
}

}  // namespace

void runChipModelTests() {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_command_table_matches_the_data_sheet);
  RUN_TEST(test_every_documented_value_is_accepted_and_no_other);
  RUN_TEST(test_each_terminal_call_changes_its_own_bit);
  RUN_TEST(test_offline_refuses_no_call);
  RUN_TEST(test_refused_calls_and_probes_do_not_count);
  RUN_TEST(test_failed_write_is_unproven_until_read_or_written);
  RUN_TEST(test_write_that_was_not_sent_changes_no_knowledge);
  RUN_TEST(test_state_is_marked_before_the_write_goes_out);
  RUN_TEST(test_invalidate_device_state_sends_nothing_and_ends_the_trust);
  RUN_TEST(test_one_different_read_ends_the_trust_in_both_registers);
  RUN_TEST(test_full_readback_after_a_restart_proves_both_registers);
  RUN_TEST(test_read_that_agrees_proves_only_its_own_register);
  RUN_TEST(test_probe_marks_a_difference_and_proves_nothing);
  RUN_TEST(test_malformed_answer_ends_the_trust);
  RUN_TEST(test_last_address_read_after_a_restart_is_not_taken_as_tcon);
  RUN_TEST(test_step_prediction_and_pointer);
  RUN_TEST(test_partly_done_steps_are_unknown_and_not_repeated);
  RUN_TEST(test_restore_defaults_stops_after_a_failed_wiper_write);
  RUN_TEST(test_commands_in_one_transfer);
  RUN_TEST(test_commands_are_checked_before_the_transfer);
  RUN_TEST(test_commands_cut_off_at_each_byte);
  RUN_TEST(test_continuous_read);
  RUN_TEST(test_refused_calls_change_nothing);
  RUN_TEST(test_bind_state_ends_with_the_session);
  RUN_TEST(test_random_calls_never_give_a_false_proof);
}
