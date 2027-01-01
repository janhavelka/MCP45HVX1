// Diagnostic console of the MCP45HVX1, one source for Arduino, ESP-IDF and the PC test.
#pragma once

#include <MCP45HVX1/MCP45HVX1.h>

#include "testkit/testkit_console.h"
#include "testkit/testkit_i2c.h"

/// What the main program gives to the console.
struct Mcp45hvx1Board {
  testkit::Port& port;
  testkit::I2cBus& bus;
  const char* commit;     // 40 digits or "unknown"
  const char* gitStatus;  // clean, dirty or unknown
  // The chip at the start
  uint8_t address = 0x3C;
  MCP45HVX1::Resolution resolution = MCP45HVX1::Resolution::Bits8;
  MCP45HVX1::ResistanceOption resistance = MCP45HVX1::ResistanceOption::R10K;
};

/// One object per program, because the rows of the table reach it through a pointer.
class Mcp45hvx1Console {
 public:
  explicit Mcp45hvx1Console(const Mcp45hvx1Board& mainBoard);

  /// Frees the bus and starts the driver, which only reads the chip. Port and bus must have begun.
  void start();
  /// One turn of the loop.
  void poll() { console.poll(); }
  /// For the PC test.
  static const testkit::Row* table(size_t& rows);

  // ---------------------------------------------------------------- for the rows
  /// Tells the console what every write did. Driver and rows use the bus only through it.
  class ReportedBus final : public testkit::I2cBus {
   public:
    explicit ReportedBus(Mcp45hvx1Console& owner) : owner_(owner) {}
    testkit::I2cResult transfer(uint8_t address, const uint8_t* tx, size_t txSize, uint8_t* rx, size_t rxSize, uint32_t limitMs) override;
    testkit::I2cResult probe(uint8_t address, uint32_t limitMs) override { return owner_.board.bus.probe(address, limitMs); }
    testkit::I2cReset reset(bool nineOnes) override { return owner_.board.bus.reset(nineOnes); }

   private:
    Mcp45hvx1Console& owner_;
  };

  const Mcp45hvx1Board board;
  const testkit::Identity identity;
  testkit::Console console;
  ReportedBus bus;
  MCP45HVX1::MCP45HVX1 driver;
  // For the next init
  uint8_t address = board.address;
  MCP45HVX1::Resolution resolution = board.resolution;
  MCP45HVX1::ResistanceOption resistance = board.resistance;
  uint8_t started = 0;  // address of the last good init, 0: there was none yet
};
