// The shipped console with the driver and a model of the chip. `pio test -e native_console -a --write` writes the stored
// session and the list of commands in the README anew.
#include <unity.h>

#include "../testkit/testkit_rig.h"
#include "ModelBoard.h"

using namespace testkit;
using MCP45HVX1::Err;
using MCP45HVX1::Resolution;
using MCP45HVX1::Status;

namespace {

const std::string ROOT = folderOf(__FILE__) + "../../";
constexpr uint8_t OPEN = 0xF8;  // A, W and B open, no shutdown

#define GOOD(text) TEST_ASSERT_EQUAL_STRING("", (text).c_str())
#define HAS(text, part) TEST_ASSERT_TRUE_MESSAGE(has(text, part), (std::string(part) + " is not in\n" + (text)).c_str())
#define HAS_NOT(text, part) TEST_ASSERT_FALSE_MESSAGE(has(text, part), (std::string(part) + " is in\n" + (text)).c_str())

Table table() {
  size_t rows = 0;
  const Row* first = Mcp45hvx1Console::table(rows);
  return {first, first + rows};
}

/// What the board has at its start.
struct Setup {
  bool isEightBit = true;
  bool isDead = false;
  I2cLines lines = I2cLines::Free;
};

/// Console, driver and one chip at 0x3C. Its registers are not the ones after power on, so a lost value shows.
struct Bench {
  FakeWire wire;
  ModelBus bus{wire};
  Rig rig{[this] { return wire.clock; }, [this] { ++wire.clock; }, [this] { console.poll(); }};
  Mcp45hvx1Console console;
  std::string startText;

  explicit Bench(const Setup& s = {})
      : console({rig, bus, "0123456789abcdef0123456789abcdef01234567", "clean", 0x3C, s.isEightBit ? Resolution::Bits8 : Resolution::Bits7}) {
    wire.chips = {{0x3C, static_cast<uint8_t>(s.isEightBit ? 0xFF : 0x7F)}};
    chip().wiper = 0x21;
    chip().tcon = 0xFD;
    bus.isDead = s.isDead;
    bus.lines = s.lines;
    console.start();
    startText = rig.say("");
  }
  FakeChip& chip() { return wire.chips[0]; }
  size_t started = 0;  // transfers before the line of forEachTransfer()
  bool isAt(uint8_t wiper, uint8_t tcon) { return chip().wiper == wiper && chip().tcon == tcon; }
  /// The transfer after the next `skip` ones fails. The chip has taken the first `heard` bytes of it.
  void lose(size_t skip, size_t heard) { wire.failLater(skip, heard, Status::Error(Err::I2C_TIMEOUT, "", 263)); }
};

/// The rows that change something, each with a value that the chip does not have yet.
const Lines WRITES = {"wiper 100 confirm",  "wiper max confirm",   "frac 0.25 confirm",      "inc 200 confirm",      "dec 3 confirm",
                      "tcon 0xFB confirm",  "term b off confirm",  "term w on confirm",      "mode bw confirm",      "shutdown on confirm",
                      "defaults confirm",   "set 9 0xFF confirm",  "wreg 0 5 confirm",       "wreg 4 0xFF confirm",  "send 040040ff0009 confirm",
                      "gc wiper 7 confirm", "gc tcon 255 confirm", "gc inc confirm",         "gc dec confirm",       "off",
                      "stress mix 3 confirm", "selftest output confirm"};
bool isTest(const std::string& line) { return starts(line, "stress") || starts(line, "selftest"); }

/// Runs the line on a new bench again and again. prepare(bench, n) makes the fault at transfer n, check(text, bench, n) looks at
/// the end. Both start at 1, and the last n is the first one that the line does not reach.
template <class Prepare, class Check>
void forEachTransfer(const std::string& line, Prepare&& prepare, Check&& check) {
  for (size_t n = 1;; ++n) {
    Bench b;
    b.started = b.bus.transfers;
    prepare(b, n);
    const std::string text = b.rig.say(line);
    if (b.bus.transfers - b.started < n) return;
    check("transfer " + std::to_string(n) + " of " + line + "\n" + text, b, n);
    TEST_ASSERT_TRUE_MESSAGE(n < 400, line.c_str());
  }
}

// ---------------------------------------------------------------- documents
bool isWriting = false;  // --write

void test_the_session_is_as_stored() {
  Bench b;
  b.wire.chips.push_back({0x3D, 0x7F});
  GOOD(session(b.rig, b.startText, table(), ROOT + "test/test_console/session.txt", isWriting));
}
void test_the_readme_has_the_list_of_the_console() {
  Bench b;
  GOOD(commandList(b.rig, ROOT + "README.md", isWriting));
}
void test_the_console_takes_the_commands_of_the_documents() {
  Bench b;
  GOOD(documented(b.rig, ROOT));
}

// ---------------------------------------------------------------- lost and damaged transfers
/// Each transfer of each command that writes is lost once, before or after the chip has taken it. The end says so, and the next
/// commands work.
void test_one_lost_transfer_is_told_and_blocks_nothing() {
  for (const std::string& line : WRITES) {
    for (const size_t heard : {0U, 1U, 64U}) {
      forEachTransfer(
          line, [&](Bench& b, size_t n) { b.lose(n - 1, heard); },
          [&](const std::string& text, Bench& b, size_t) {
            HAS(text, "I2C_TIMEOUT");
            HAS_NOT(text, "verified=yes");
            HAS(b.rig.say("off"), "verified=yes");
            TEST_ASSERT_EQUAL_HEX8(OPEN, b.chip().tcon);
            HAS(b.rig.say("wiper 5 confirm"), "verified=yes");
            HAS(b.rig.say("inc 2 confirm"), "verified=yes");
            TEST_ASSERT_TRUE(b.isAt(7, OPEN));
          });
    }
  }
}

/// Each byte that goes to the chip arrives once with a wrong bit, and the bus reports nothing. Then the end never says that the
/// chip has what was asked for.
void test_a_write_is_only_verified_by_what_the_chip_has() {
  for (const std::string& line : WRITES) {
    Bench good;
    good.rig.say(line);
    const FakeChip wanted = good.chip();
    for (const uint8_t bit : {0x01, 0x04, 0x10, 0x80}) {
      for (size_t byte = 0; byte < 6; ++byte) {
        forEachTransfer(
            line,
            [&](Bench& b, size_t n) {
              b.bus.flipAt = b.started + n;
              b.bus.flipByte = byte;
              b.bus.flipBits = bit;
            },
            [&](const std::string& text, Bench& b, size_t) {
              if (b.isAt(wanted.wiper, wanted.tcon)) return;
              HAS_NOT(text, isTest(line) ? "restored=yes" : "verified=yes");
            });
      }
    }
  }
}

/// After the first fault a test sends no further value, puts the old ones back, and connects nothing before the chip has shown
/// that the wiper is at its old place. At no time anything is connected with the wiper elsewhere. A transfer is lost before (0) or after (64) the chip has taken it, or in the middle.
/// WRONG: it is not lost, but shows another wiper.
void test_a_test_puts_everything_back_after_a_failed_step() {
  constexpr size_t WRONG = 99;
  for (const std::string line : {"selftest output confirm", "stress mix 4 confirm"}) {
    for (const size_t heard : {size_t{0}, size_t{1}, size_t{2}, size_t{64}, WRONG}) {
      int faults = 0;
      bool isProven = false;
      std::string wrong;
      forEachTransfer(
          line,
          [&](Bench& b, size_t n) {
            heard == WRONG ? void(b.bus.flipAnswerAt = b.started + n) : b.lose(n - 1, heard);
            isProven = false;
            b.bus.afterTransfer = [&, lost = b.started + n] {
              const FakeWire::Frame& f = b.wire.frames.back();
              if (b.chip().tcon != OPEN && b.chip().wiper != 0x21) wrong += " connected after " + std::to_string(b.bus.transfers);
              if (b.bus.transfers <= lost || (heard == WRONG && !b.bus.isAnswerFlipped)) return;
              if (f.asked) isProven |= f.sent == std::vector<uint8_t>{0x0C} && b.chip().wiper == 0x21;
              else if (f.sent == std::vector<uint8_t>{0x00, 0x21}) isProven = false;
              else if (f.sent != std::vector<uint8_t>{0x40, OPEN} && !(isProven && f.sent == std::vector<uint8_t>{0x40, 0xFD})) wrong += " " + std::to_string(b.bus.transfers);
            };
          },
          [&](const std::string& text, Bench& b, size_t n) {
            if (heard == WRONG && (n == 1 || !b.bus.isAnswerFlipped)) return wrong.clear();  // the first one says what is old
            ++faults;
            TEST_ASSERT_TRUE_MESSAGE(b.isAt(0x21, 0xFD), text.c_str());
            TEST_ASSERT_EQUAL_STRING_MESSAGE("", wrong.c_str(), text.c_str());
            HAS(text, heard == WRONG ? "REGISTER_MISMATCH" : "I2C_TIMEOUT");
            if (n > 2) HAS(text, "restored=yes");  // the first two only look at the chip
          });
      TEST_ASSERT_GREATER_THAN_INT(8, faults);
    }
  }
}

/// The bus stays dead. The chip may still hear the writes.
void test_a_test_says_when_it_cannot_put_the_registers_back() {
  for (const bool hears : {false, true}) {
    for (const std::string line : {"selftest output confirm", "stress mix 4 confirm"}) {
      forEachTransfer(
          line,
          [&](Bench& b, size_t n) {
            b.bus.beforeTransfer = [&b, hears, end = b.started + n](size_t number) {
              if (number < end) return;
              hears ? b.lose(0, 64) : b.lose(0, 0);
            };
          },
          [&](const std::string& text, Bench& b, size_t n) {
            HAS(text, "I2C_TIMEOUT");
            if (n <= 2) return;  // nothing was written yet
            HAS(text, "restored=no");
            b.bus.beforeTransfer = nullptr;
            HAS(b.rig.say("set 0x21 0xFD confirm"), "verified=yes");
            TEST_ASSERT_TRUE(b.isAt(0x21, 0xFD));
          });
    }
  }
}

void test_a_stop_at_any_time_puts_everything_back() {
  for (const std::string line : {"selftest output confirm", "stress mix 4 confirm"}) {
    for (int stopAt = 1;; ++stopAt) {
      Bench b;
      int looks = 0;
      b.rig.onQuiet = [&] {
        if (++looks == stopAt) b.rig.type("cancel\n");
      };
      const std::string text = b.rig.say(line);
      TEST_ASSERT_TRUE_MESSAGE(b.isAt(0x21, 0xFD), text.c_str());
      HAS(text, "restored=yes");
      if (!has(text, "stopped=")) {
        TEST_ASSERT_GREATER_THAN_INT(4, stopAt);
        break;
      }
    }
  }
}

// ---------------------------------------------------------------- reading
/// Every row that only reads, also if any of its transfers is lost: nothing but read commands goes to the chip.
void test_reading_writes_nothing() {
  for (const Row& row : table()) {
    if (row.cls != Class::Read && row.cls != Class::Cached) continue;
    const std::string line = starts(row.name, "stress") ? "stress 3" : lineOf(row);
    forEachTransfer(
        line, [](Bench& b, size_t n) { b.wire.frames.clear(), b.lose(n - 1, 0); },
        [](const std::string& text, Bench& b, size_t) {
          TEST_ASSERT_TRUE_MESSAGE(b.isAt(0x21, 0xFD), text.c_str());
          for (const FakeWire::Frame& f : b.wire.frames) {
            TEST_ASSERT_TRUE_MESSAGE(f.asked && (f.sent.empty() || (f.sent.size() == 1 && (f.sent[0] & 0x0C) == 0x0C)), text.c_str());
          }
        });
  }
}

void test_the_self_test_notices_each_wrong_answer() {
  constexpr size_t PROBE = 3, RECOVER = 18;  // these two calls show no value
  forEachTransfer(
      "selftest",
      [](Bench& b, size_t n) {
        b.bus.flipAnswerAt = b.started + n;
        b.bus.flipWiper = b.bus.flipOther = 0x0F;
      },
      [](const std::string& text, Bench&, size_t n) {
        if (n != PROBE && n < RECOVER) HAS(text, "REGISTER_MISMATCH");
      });
}

void test_a_restart_of_the_chip_is_visible() {
  Bench b;
  b.bus.beforeTransfer = [&](size_t number) {
    if (number == 100) b.chip().restart();
  };
  const std::string text = b.rig.say("stress 100");
  HAS(text, "REGISTER_MISMATCH");
  HAS_NOT(text, "failed=0");

  b.chip().wiper = 0x21;
  b.chip().restart();
  HAS(b.rig.say("config"), "wiper: 127");
  HAS(b.rig.say("config"), "tcon: 0xff");
}

/// Each sample writes other values than those after power on and looks for them again in the next one. Directly before a
/// transfer that writes both registers a restart leaves no trace.
void test_mixed_stress_sees_a_restart() {
  constexpr size_t START = 2 + 3, SAMPLE = 5, WRITE = 3;  // transfers, and the one in a sample that writes
  forEachTransfer(
      "stress mix 4 confirm",
      [](Bench& b, size_t n) {
        b.bus.beforeTransfer = [&b, at = b.started + n](size_t number) {
          if (number == at) b.chip().restart();
        };
      },
      [](const std::string& text, Bench& b, size_t n) {
        HAS(text, "restored=yes");
        if (n > 2) TEST_ASSERT_TRUE_MESSAGE(b.isAt(0x21, 0xFD), text.c_str());  // the first two read what has to come back
        if (n > 1 && n <= START + 4 * SAMPLE && (n <= START || (n - START) % SAMPLE != WRITE)) HAS(text, "MISMATCH");
      });
}

// ---------------------------------------------------------------- off
void expectOff(Bench& b, const char* where) {
  const uint8_t wiper = b.chip().wiper;
  const size_t first = b.wire.frames.size();
  const std::string text = std::string(where) + "\n" + b.rig.say("off");
  TEST_ASSERT_TRUE_MESSAGE(b.isAt(wiper, OPEN), text.c_str());
  HAS(text, "verified=yes");
  for (size_t i = first; i < b.wire.frames.size(); ++i) {
    const FakeWire::Frame& f = b.wire.frames[i];
    if (!f.asked) TEST_ASSERT_TRUE_MESSAGE((f.sent == std::vector<uint8_t>{0x40, OPEN}), text.c_str());
  }
}
/// The runner ends a load with it, whatever happened before. It never asks and never connects anything.
void test_off_works_in_every_state() {
  {
    Bench b;
    expectOff(b, "after the start");
    expectOff(b, "again");
  }
  for (const char* const line : {"invalidate", "wiper 3 confirm", "shutdown on confirm", "recover", "last"}) {
    Bench b;
    b.lose(0, 64);
    b.rig.say(line);
    b.wire.fault = {};
    b.chip().tcon = 0xFF;
    expectOff(b, line);
  }
  {
    Bench b;  // OFFLINE
    b.bus.isDead = true;
    for (int i = 0; i < 6; ++i) b.rig.say("read");
    b.bus.isDead = false;
    HAS(b.rig.say("status"), "OFFLINE");
    expectOff(b, "offline");
  }
  {
    Bench b({true, true});  // the chip comes after the start of the ESP32, its terminals are connected
    b.bus.isDead = false;
    HAS(b.startText, "[E] init: ");
    HAS(b.rig.say("off"), "addr: 0x3c");
    TEST_ASSERT_TRUE(b.isAt(0x21, OPEN));
    b.chip().restart();
    expectOff(b, "without a started driver");
  }
  {
    Bench b;  // the init of another address has failed
    b.rig.say("addr 0x3E");
    HAS(b.rig.say("init"), "[E] init: ");
    HAS(b.rig.say("status"), "UNINIT");
    expectOff(b, "after a failed init");
  }
  for (const std::string line : {"stress 1000", "stress mix 1000 confirm", "selftest output confirm"}) {
    Bench b;
    const std::string text = b.rig.say(line, {"off"});
    if (has(line, "stress")) HAS(text, "stopped by off");
    expectOff(b, "after a test that it has ended");
  }
}
/// It says so when the terminals may still be connected.
void test_off_tells_a_lost_transfer() {
  for (const bool isStarted : {true, false}) {
    for (const size_t n : {1U, 2U}) {
      Bench b({true, !isStarted});
      b.bus.isDead = false;
      b.lose(n - 1, 0);
      const std::string text = b.rig.say("off");
      HAS(text, "I2C_TIMEOUT");
      HAS_NOT(text, "verified=yes");
      HAS(text, n == 1 ? "effect=unknown" : "effect=changed");
      expectOff(b, "again");
    }
  }
}

// ---------------------------------------------------------------- selection and refusals
void test_addr_and_variant_change_only_the_next_init() {
  Bench b;
  b.wire.chips.push_back({0x3D, 0x7F});
  const size_t before = b.bus.transfers;
  HAS(b.rig.say("addr 0x3D"), "used: 0x3c");
  HAS(b.rig.say("variant hv31"), "used: hv51");
  HAS(b.rig.say("rab 50k"), "used: 10k");
  TEST_ASSERT_EQUAL(before, b.bus.transfers);
  HAS(b.rig.say("wiper 200 confirm"), "verified=yes");
  TEST_ASSERT_EQUAL_HEX8(200, b.chip().wiper);

  HAS(b.rig.say("init"), "[I] init: OK");
  HAS(b.rig.say("info"), "taps: 128");
  HAS(b.rig.say("wiper 128 confirm"), "INVALID_PARAM");
  HAS(b.rig.say("wiper max confirm"), "verified=yes");
  HAS(b.rig.say("off"), "verified=yes");
  TEST_ASSERT_TRUE(b.isAt(200, 0xFD));
  TEST_ASSERT_EQUAL_HEX8(0x7F, b.wire.chips[1].wiper);
  TEST_ASSERT_EQUAL_HEX8(OPEN, b.wire.chips[1].tcon);
}

/// A wrong number or a missing word: nothing goes to the chip, and the end says that nothing has changed.
void test_refused_lines_write_nothing() {
  for (const bool isEightBit : {true, false}) {
    for (const std::string line : {"wiper 100", "wiper 256 confirm", "frac 1.1 confirm", "inc 0 confirm", "tcon 0xFF", "term a off", "mode pot", "shutdown off",
                                   "defaults", "set 1 0xFF", "wreg 0 5", "wreg 1 5 confirm", "wreg 3 5 confirm", "wreg 5 5 confirm", "reg 2", "reg 0 33",
                                   "send 00 confirm", "send 0005", "send 0405 confirm", "send 1005 confirm", "send 44 confirm", "send 0c confirm",
                                   "send 4c00 confirm", "send 04000240 confirm", "gc wiper 3", "gc inc", "busrecover", "stress mix 5", "selftest output",
                                   "addr 0x40", "addr 0x3B", "variant 9", "wiper", "gc"}) {
      Bench b({isEightBit});
      const std::string text = b.rig.say(line);
      if (line != "wiper") HAS(text, "[E] ");
      HAS_NOT(text, "effect=changed");
      HAS_NOT(text, "effect=unknown");
      TEST_ASSERT_TRUE_MESSAGE(b.isAt(0x21, 0xFD), text.c_str());
    }
  }
  const std::string many = "send " + std::string(128, '0') + "0 confirm";
  Bench b({false});
  for (const std::string& line : {many, std::string("wiper 128 confirm"), std::string("set 128 0xFF confirm"), std::string("gc wiper 128 confirm"),
                                 std::string("wreg 0 128 confirm"), std::string("send 0080 confirm")}) {
    HAS(b.rig.say(line), "[E] ");
    TEST_ASSERT_TRUE_MESSAGE(b.isAt(0x21, 0xFD), line.c_str());
  }
}

/// A step is only sent from a known place. The row reads the chip first, so it works after any fault.
void test_the_general_call_reaches_every_chip() {
  Bench b;
  b.wire.chips.push_back({0x3D, 0xFF});
  HAS(b.rig.say("gc wiper 9 confirm"), "verified=yes");
  HAS(b.rig.say("gc inc confirm"), "verified=yes");
  HAS(b.rig.say("gc tcon 0xF8 confirm"), "verified=yes");
  TEST_ASSERT_TRUE(b.isAt(10, OPEN));
  TEST_ASSERT_EQUAL_HEX8(10, b.wire.chips[1].wiper);
  TEST_ASSERT_EQUAL_HEX8(OPEN, b.wire.chips[1].tcon);
}

// ---------------------------------------------------------------- start
void test_a_start_without_a_chip_is_told() {
  Bench dead({true, true});
  HAS(dead.startText, "[E] init: I2C_ERROR");
  for (const Row& row : table()) {
    if (row.cls == Class::Cached || row.isOff || row.builtin != Row::Builtin::None || has(row.name, "busrecover")) continue;
    const std::string text = dead.rig.say(lineOf(row));
    HAS(text, "[E] ");
    HAS_NOT(text, "wiper: 0");
  }
  for (const I2cLines lines : {I2cLines::SdaLow, I2cLines::SclLow}) {
    Bench stuck({true, false, lines});
    HAS(stuck.startText, "[E] init: I2C_BUS");
    HAS(stuck.rig.say("status"), "UNINIT");
    stuck.bus.lines = I2cLines::Free;
    HAS(stuck.rig.say("busrecover confirm"), "OK");
    HAS(stuck.rig.say("init"), "[I] init: OK");
  }
  Bench b;
  TEST_ASSERT_TRUE_MESSAGE(b.isAt(0x21, 0xFD), "the start writes nothing");
}

}  // namespace

void setUp() {}
void tearDown() {}

int main(int argc, char** argv) {
  isWriting = argc > 1 && std::string(argv[1]) == "--write";
  UNITY_BEGIN();
  RUN_TEST(test_the_session_is_as_stored);
  RUN_TEST(test_the_readme_has_the_list_of_the_console);
  RUN_TEST(test_the_console_takes_the_commands_of_the_documents);
  RUN_TEST(test_one_lost_transfer_is_told_and_blocks_nothing);
  RUN_TEST(test_a_write_is_only_verified_by_what_the_chip_has);
  RUN_TEST(test_a_test_puts_everything_back_after_a_failed_step);
  RUN_TEST(test_a_test_says_when_it_cannot_put_the_registers_back);
  RUN_TEST(test_a_stop_at_any_time_puts_everything_back);
  RUN_TEST(test_reading_writes_nothing);
  RUN_TEST(test_the_self_test_notices_each_wrong_answer);
  RUN_TEST(test_a_restart_of_the_chip_is_visible);
  RUN_TEST(test_mixed_stress_sees_a_restart);
  RUN_TEST(test_off_works_in_every_state);
  RUN_TEST(test_off_tells_a_lost_transfer);
  RUN_TEST(test_addr_and_variant_change_only_the_next_init);
  RUN_TEST(test_refused_lines_write_nothing);
  RUN_TEST(test_the_general_call_reaches_every_chip);
  RUN_TEST(test_a_start_without_a_chip_is_told);
  return UNITY_END();
}
