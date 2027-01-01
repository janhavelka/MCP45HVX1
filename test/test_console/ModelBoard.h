// The shipped console with a model of the chip on a bus that can lose and damage transfers. For the test of the console and for
// the program that the test of the hardware test plan runs.
#pragma once

#include <functional>

#include "../FakeMcp45hvx1.h"
#include "common/Mcp45hvx1Console.h"

/// The bus of the console. A transfer takes 1 ms of the clock of the wire.
class ModelBus final : public testkit::I2cBus {
 public:
  explicit ModelBus(FakeWire& wire) : wire_(wire) {}

  testkit::I2cResult transfer(uint8_t address, const uint8_t* tx, size_t txSize, uint8_t* rx, size_t rxSize, uint32_t limitMs) override {
    const size_t number = ++transfers;
    ++wire_.clock;
    if (beforeTransfer) beforeTransfer(number);
    if (isDead) return result(Status::Error(Err::I2C_ERROR, ""));
    if (number == ignoreAt) return result(Status::Ok());
    std::vector<uint8_t> sent(tx, tx + txSize);
    if (number == flipAt && !rxSize && flipByte < txSize) sent[flipByte] ^= flipBits;
    const Status s = FakeWire::writeRead(address, sent.data(), txSize, rx, rxSize, limitMs, &wire_);
    if (number == flipAnswerAt && rxSize && s.ok()) {
      const uint8_t bits = tx && tx[0] == 0x0C ? flipWiper : flipOther;
      rx[1] ^= bits;
      isAnswerFlipped = bits != 0;
    }
    if (afterTransfer) afterTransfer();
    return result(s);
  }
  testkit::I2cResult probe(uint8_t address, uint32_t) override {
    ++wire_.clock;
    if (isDead) return result(Status::Error(Err::I2C_TIMEOUT, ""));
    for (const FakeChip& chip : wire_.chips) {
      if (chip.isPowered && chip.address == address) return result(Status::Ok());
    }
    testkit::I2cResult nobody = result(Status::Error(Err::I2C_NACK_ADDR, ""));
    nobody.cause = testkit::I2cCause::Nack;  // only a probe can prove it
    return nobody;
  }
  testkit::I2cReset reset(bool) override { return {lines, 0}; }

  size_t transfers = 0;
  bool isDead = false;
  testkit::I2cLines lines = testkit::I2cLines::Free;
  size_t ignoreAt = 0;  // This write is acknowledged, and the chip does nothing.
  // The chip gets a wrong bit in this transfer, if it is a write, and nobody notices.
  size_t flipAt = 0, flipByte = 0;
  uint8_t flipBits = 0;
  // This transfer shows another value than the chip has. flipWiper: if it asks for the wiper.
  size_t flipAnswerAt = 0;
  uint8_t flipWiper = 0x01, flipOther = 0;
  bool isAnswerFlipped = false;
  std::function<void(size_t number)> beforeTransfer;
  std::function<void()> afterTransfer;

 private:
  using Status = ::MCP45HVX1::Status;
  using Err = ::MCP45HVX1::Err;

  static testkit::I2cResult result(const Status& s) {
    testkit::I2cResult r;
    r.sent = true;
    r.cause = s.ok() ? testkit::I2cCause::Ok : s.code == Err::I2C_TIMEOUT ? testkit::I2cCause::Timeout : testkit::I2cCause::Error;
    r.maybeNack = r.cause == testkit::I2cCause::Error;
    r.raw = s.ok() ? 0 : r.maybeNack ? -1 : 263;
    return r;
  }
  FakeWire& wire_;
};
