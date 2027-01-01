// The I2C callbacks of the examples, and the bus reset against a model of the chip that hears every clock. test_basic.cpp
// calls runBusTests().
#include <unity.h>

#include <string>
#include <vector>

#include "../FakeMcp45hvx1.h"
#include "MCP45HVX1/MCP45HVX1.h"
#include "common/Mcp45hvx1Bus.h"

namespace {

using MCP45HVX1::Err;
using MCP45HVX1::Status;
using testkit::I2cCause;
using testkit::I2cLines;

/// Gives one result to every transfer and keeps what the adapter asked for.
class OneResult final : public testkit::I2cBus {
 public:
  testkit::I2cResult transfer(uint8_t address, const uint8_t* tx, size_t txSize, uint8_t* rx, size_t rxSize, uint32_t limitMs) override {
    asked = std::to_string(address) + " " + std::to_string(txSize) + " " + std::to_string(rxSize) + " " + std::to_string(limitMs);
    if (tx) asked += " " + std::to_string(tx[0]);
    if (rx && result.ok()) rx[rxSize - 1] = 0x5A;
    return result;
  }
  testkit::I2cResult probe(uint8_t, uint32_t) override { return result; }
  testkit::I2cReset reset(bool nineOnes) override {
    asked = nineOnes ? "nine ones" : "no ones";
    return lines;
  }
  testkit::I2cResult result;
  testkit::I2cReset lines;
  std::string asked;
};

void expect(Err code, int32_t detail, const Status& s) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(code), static_cast<uint8_t>(s.code));
  TEST_ASSERT_EQUAL_INT32(detail, s.detail);
}

void test_adapter_tells_what_the_bus_knows() {
  OneResult bus;
  MCP45HVX1::Config config;
  mcp45hvx1_bus::connect(config, bus);
  const uint8_t tx[] = {0x04, 0x04};
  uint8_t rx[2] = {};
  struct Case {
    I2cCause cause;
    bool sent;
    Err code;
  };
  // A failed write can have reached the chip, so an error is never called an address NACK unless a probe has proved it.
  const Case cases[] = {{I2cCause::Ok, true, Err::OK},
                        {I2cCause::Error, true, Err::I2C_ERROR},
                        {I2cCause::Timeout, true, Err::I2C_TIMEOUT},
                        {I2cCause::Nack, true, Err::I2C_NACK_ADDR},
                        {I2cCause::Timeout, false, Err::I2C_TIMEOUT},
                        {I2cCause::Error, false, Err::INVALID_PARAM}};
  for (const Case& c : cases) {
    bus.result.cause = c.cause;
    bus.result.sent = c.sent;
    bus.result.maybeNack = c.cause == I2cCause::Error;
    bus.result.raw = c.code == Err::OK ? 0 : 263;
    const int32_t detail = bus.result.raw;
    expect(c.code, detail, config.i2cWrite(0x3D, tx, 2, 50, config.i2cUser));
    TEST_ASSERT_EQUAL_STRING("61 2 0 50 4", bus.asked.c_str());
    expect(c.code, detail, config.i2cWriteRead(0x3E, tx, 1, rx, 2, 20, config.i2cUser));
    TEST_ASSERT_EQUAL_STRING("62 1 2 20 4", bus.asked.c_str());
    expect(c.code, detail, config.i2cWriteRead(0x3E, nullptr, 0, rx, 2, 20, config.i2cUser));
    TEST_ASSERT_EQUAL_STRING("62 0 2 20", bus.asked.c_str());
  }
  TEST_ASSERT_EQUAL_HEX8(0x5A, rx[1]);

  bus.lines = {I2cLines::Free, 0};
  expect(Err::OK, 0, config.busReset(config.controlUser));
  TEST_ASSERT_EQUAL_STRING("nine ones", bus.asked.c_str());
  for (const I2cLines lines : {I2cLines::SdaLow, I2cLines::SclLow, I2cLines::NotTried, I2cLines::Free}) {
    bus.lines = {lines, 259};
    expect(Err::I2C_BUS, 259, config.busReset(config.controlUser));
  }
}

/// BUSY and the other local codes mean "nothing was sent". No started transfer may end with one of them: its write would
/// stay unmarked and would not count as a failure.
void test_started_transfer_never_looks_like_one_that_was_not_sent() {
  for (const I2cCause cause : {I2cCause::Nack, I2cCause::Timeout, I2cCause::Error}) {
    for (const int flags : {0, 1, 2, 3}) {
      for (const int32_t raw : {0, 1, 2, 3, 4, 5, 8, -1, 0x103, 0x107, 0x108}) {
        testkit::I2cResult result;
        result.cause = cause;
        result.sent = true;
        result.maybeNack = flags & 1;
        result.late = flags & 2;
        result.raw = raw;
        const Status status = mcp45hvx1_bus::answer(result);
        expect(cause == I2cCause::Nack ? Err::I2C_NACK_ADDR : cause == I2cCause::Timeout ? Err::I2C_TIMEOUT : Err::I2C_ERROR, raw, status);

        FakeWire wire;
        wire.chips = {{0x3C, 0xFF}};
        MCP45HVX1::Config config;
        config.i2cWrite = FakeWire::write;
        config.i2cWriteRead = FakeWire::writeRead;
        config.i2cUser = &wire;
        MCP45HVX1::MCP45HVX1 driver;
        expect(Err::OK, 0, driver.begin(config));
        wire.failLater(0, cause == I2cCause::Nack ? 0 : 2, status);
        expect(status.code, raw, driver.writeWiper(0x12));
        TEST_ASSERT_EQUAL_UINT8(1, driver.consecutiveFailures());
        TEST_ASSERT_EQUAL(cause != I2cCause::Nack, driver.hardwareStateUncertain());
      }
    }
  }
}

/// A chip on two wires (DS20005304B 6.2): it takes a byte with its eighth bit, holds SDA low for the acknowledge, and forgets
/// a half byte at a Start.
class WiredChip final : public testkit::I2cPins {
 public:
  explicit WiredChip(uint8_t address) : chip(address, 0xFF) {}

  void setSda(bool released) override { lines(released, scl_); }
  void setScl(bool released) override { lines(master_, released); }
  bool isSdaHigh() override { return master_ && !holds_; }
  bool isSclHigh() override { return scl_; }
  void waitUs(uint32_t) override {}

  void start() {
    setSda(true);
    setScl(true);
    setSda(false);
    setScl(false);
  }
  void stop() {
    setSda(false);
    setScl(true);
    setSda(true);
  }
  /// One clock, SCL ends low. Returns what stands on SDA.
  bool clock(bool bit) {
    setSda(bit);
    setScl(true);
    const bool seen = isSdaHigh();
    setScl(false);
    return seen;
  }

  FakeChip chip;

 private:
  enum class Part { Idle, Receives, Sends };

  void lines(bool sda, bool scl) {
    const bool before = isSdaHigh(), wasHigh = scl_;
    master_ = sda;
    scl_ = scl;
    const bool now = isSdaHigh();
    if (wasHigh && scl && before != now) return now ? void(part_ = Part::Idle) : begin();
    if (!wasHigh && scl) rise(now);
    if (wasHigh && !scl) fall();
  }
  void begin() {
    part_ = Part::Receives;
    bits_ = 0;
    isAddress_ = true;
    heard_.clear();
  }
  void rise(bool bit) {
    ++bits_;
    if (part_ == Part::Receives && bits_ <= 8) byte_ = static_cast<uint8_t>(byte_ << 1 | (bit ? 1 : 0));
    if (part_ == Part::Sends && bits_ == 9 && bit) part_ = Part::Idle;  // the master wants no more
  }
  void fall() {
    if (bits_ == 9) bits_ = 0;
    holds_ = false;
    if (part_ == Part::Receives && bits_ == 8) holds_ = take();
    if (part_ == Part::Sends && bits_ < 8) holds_ = !(answer_[isSecond_] >> (7 - bits_) & 1);
    if (part_ == Part::Sends && bits_ == 7) isSecond_ = !isSecond_;
    if (isReading_ && bits_ == 8) {  // behind the acknowledge of the address
      part_ = Part::Sends;
      isReading_ = isSecond_ = false;
      answer_[0] = 0x00;
      answer_[1] = chip.pointer == 0x04 ? chip.tcon : chip.wiper;
    }
  }
  bool take() {
    if (isAddress_) {
      isAddress_ = false;
      const bool mine = byte_ >> 1 == chip.address;
      if (!mine) part_ = Part::Idle;
      isReading_ = mine && (byte_ & 1);
      return mine;
    }
    heard_.push_back(byte_);
    const bool isWhole = heard_.size() == 2 || (byte_ & 0x0C) != 0;  // a write waits for its value
    const bool good = !isWhole || chip.write(heard_.data(), heard_.size()) == heard_.size();
    if (isWhole) heard_.clear();
    return good;
  }

  bool master_ = true, scl_ = true, holds_ = false, isAddress_ = false, isReading_ = false, isSecond_ = false;
  Part part_ = Part::Idle;
  int bits_ = 0;
  uint8_t byte_ = 0, answer_[2] = {};
  std::vector<uint8_t> heard_;
};

/// Sends the first clocks of the bytes, an acknowledge behind each one. Then the master is gone: nobody ends the transfer.
void cutOff(WiredChip& bus, const std::vector<uint8_t>& bytes, size_t clocks, bool sclHigh) {
  bus.start();
  for (size_t i = 0; i < clocks; ++i) bus.clock(i % 9 == 8 || (bytes[i / 9] >> (7 - i % 9) & 1));
  bus.setSda(true);
  bus.setScl(sclHigh);
}
/// Reads the register that was used last.
uint8_t read(WiredChip& bus) {
  uint16_t value = 0;
  bus.start();
  for (int i = 7; i >= 0; --i) bus.clock((0x3C << 1 | 1) >> i & 1);
  TEST_ASSERT_FALSE(bus.clock(true));
  for (int i = 0; i < 18; ++i) {
    const bool bit = bus.clock(i != 8);  // acknowledge the first byte only
    if (i % 9 != 8) value = static_cast<uint16_t>(value << 1 | (bit ? 1 : 0));
  }
  bus.stop();
  TEST_ASSERT_EQUAL_HEX8(0, value >> 8);
  return static_cast<uint8_t>(value);
}

/// The ESP32 restarts in the middle of a write. The chip then has the old value or the whole new one, and never a part of it.
void test_bus_reset_does_not_finish_a_write_that_was_cut_off() {
  const std::vector<uint8_t> frame = {0x3C << 1, 0x00, 0x10};  // wiper to 10h
  int damaged = 0;
  for (const bool sclHigh : {false, true}) {
    for (size_t clocks = 0; clocks <= 27; ++clocks) {
      WiredChip bus(0x3C);
      bus.chip.wiper = 0x21;
      cutOff(bus, frame, clocks, sclHigh);
      const uint8_t before = bus.chip.wiper;
      TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(I2cLines::Free), static_cast<uint8_t>(testkit::i2cFreeLines(bus, true)));
      TEST_ASSERT_EQUAL_HEX8(before, bus.chip.wiper);
      TEST_ASSERT_EQUAL_HEX8(0xFF, bus.chip.tcon);
      TEST_ASSERT_EQUAL_HEX8(before, read(bus));

      // Without the first Start the same clocks finish the write with ones.
      WiredChip other(0x3C);
      other.chip.wiper = 0x21;
      cutOff(other, frame, clocks, sclHigh);
      for (int i = 0; i < 9; ++i) other.clock(true);
      damaged += other.chip.wiper != 0x21 && other.chip.wiper != 0x10;
    }
  }
  TEST_ASSERT_GREATER_THAN_INT(0, damaged);
}

/// A chip that sends holds SDA low for each 0. The first byte of its answer has eight of them.
void test_bus_reset_ends_a_read_that_was_cut_off() {
  for (size_t clocks = 0; clocks <= 27; ++clocks) {
    WiredChip bus(0x3C);
    bus.chip.wiper = 0x21;
    cutOff(bus, {0x3C << 1 | 1, 0xFF, 0xFF}, clocks, false);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(I2cLines::Free), static_cast<uint8_t>(testkit::i2cFreeLines(bus, true)));
    TEST_ASSERT_EQUAL_HEX8(0x21, read(bus));
  }
}

}  // namespace

void runBusTests() {
  RUN_TEST(test_adapter_tells_what_the_bus_knows);
  RUN_TEST(test_started_transfer_never_looks_like_one_that_was_not_sent);
  RUN_TEST(test_bus_reset_does_not_finish_a_write_that_was_cut_off);
  RUN_TEST(test_bus_reset_ends_a_read_that_was_cut_off);
}
