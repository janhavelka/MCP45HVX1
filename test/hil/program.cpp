// The shipped console with a model of the chip as a program on stdin and stdout, in real time. tools/test_mcp45hvx1_plan.py runs
// the plan against it. Usage: program [file for the settings] [anything, if no other chip may change] [command number event: when the
// console gets this command for the n-th time, the chip starts again (restart) or its next transfer is lost (lose)]
#include <cstdio>
#include <string>

#include "../test_console/ModelBoard.h"
#include "common/testkit/testkit_program.h"

namespace {

constexpr uint8_t ADDRESS = 0x3C;
constexpr bool IS_HV51 = true, IS_BUILT_FOR_HV51 = true;
constexpr uint8_t OPEN = 0xF8;  // any other value connects A, W or B, a shutdown connects W to B

/// Tells each line before the console runs it.
struct ListeningPort : testkit::ProgramPort {
  std::function<void(const std::string& line)> onLine;
  int read() override {
    const int c = ProgramPort::read();
    if (c == '\n') onLine(line_), line_.clear();
    else if (c != NONE) line_ += static_cast<char>(c);
    return c;
  }

 private:
  std::string line_;
};

}  // namespace

int main(int argc, char** argv) {
  ListeningPort port;
  FakeWire wire;
  ModelBus bus(wire);
  wire.chips = {{ADDRESS, static_cast<uint8_t>(IS_HV51 ? 0xFF : 0x7F)}};
  FakeChip& chip = wire.chips[0];
  chip.wiper = 0x21;  // other values than after power on, so a lost one shows
  chip.tcon = 0xFD;
  Mcp45hvx1Console console({port, bus, "0123456789abcdef0123456789abcdef01234567", "clean", ADDRESS, IS_BUILT_FOR_HV51 ? MCP45HVX1::Resolution::Bits8 : MCP45HVX1::Resolution::Bits7});

  int seen = 0;
  port.onLine = [&](const std::string& line) {
    if (argc < 6 || (line != argv[3] && line.find(std::string(" ") + argv[3] + " *") == std::string::npos) || ++seen != std::atoi(argv[4])) return;
    if (std::string(argv[5]) == "restart") chip.restart();
    else wire.failLater(0, 0, MCP45HVX1::Status::Error(MCP45HVX1::Err::I2C_TIMEOUT, "", 263));
  };

  // One line with all that a run can change, at the start and after each change.
  std::FILE* const file = argc > 1 ? std::fopen(argv[1], "w") : nullptr;
  std::string last;
  const auto note = [&] {
    std::string line;
    for (const FakeChip& one : wire.chips) line += std::to_string(one.wiper) + ' ' + std::to_string(one.tcon) + ' ';
    line += "selected " + std::to_string(console.address) + ' ' + std::to_string(static_cast<int>(console.resolution)) + ' ' + std::to_string(static_cast<int>(console.resistance));
    line += console.driver.getSettings().hardwareStateUncertain ? " unproven" : " proven";
    if (!file || line == last) return;
    std::fprintf(file, "%s\n", line.c_str());
    std::fflush(file);
    last = line;
  };

  // What no run may do, also not with a fault: move the wiper while A, W or B is connected, or connect them with the wiper at
  // another place than at the start.
  FakeChip before = chip;
  const uint8_t old = chip.wiper;
  const std::vector<FakeChip> others = wire.chips;
  // About the time of a transfer of 4 bytes at 380 kHz. Without it stress 100000 ends before the runner cancels it after 1 s.
  bus.beforeTransfer = [&](size_t) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(100);
    while (std::chrono::steady_clock::now() < end) {
    }
    before = chip;
  };
  bus.afterTransfer = [&] {
    if (chip.connectedMoves != before.connectedMoves) std::fprintf(stderr, "the wiper went from %u to %u while A, W or B was connected\n", before.wiper, chip.wiper);
    if (chip.tcon != OPEN && chip.tcon != before.tcon && chip.wiper != old) std::fprintf(stderr, "TCON %02X with the wiper at %u, it was at %u\n", chip.tcon, chip.wiper, old);
    for (size_t i = 1; i < wire.chips.size() && argc > 2; ++i) {
      if (wire.chips[i].wiper != others[i].wiper || wire.chips[i].tcon != others[i].tcon) std::fprintf(stderr, "the chip at 0x%02X has changed\n", wire.chips[i].address);
    }
    wire.frames.clear();
    note();
  };
  console.start();
  port.run([&] {
    console.poll();
    note();
  });
}
