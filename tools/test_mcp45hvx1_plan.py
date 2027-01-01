"""Tests the plan of run_mcp45hvx1_hil.py on this PC, against the shipped console with a model of the chip. Needs g++ (or CXX).
Usage: python tools/test_mcp45hvx1_plan.py [part of a name ...], or --program FILE to build only the program."""
import sys
from pathlib import Path

from testkit.plan_test import SETTINGS, Run, main

ROOT = Path(__file__).resolve().parents[1]
CONSOLE, MODEL, BUS, PROGRAM = "examples/common/Mcp45hvx1Console.cpp", "test/FakeMcp45hvx1.h", "test/test_console/ModelBoard.h", "test/hil/program.cpp"
COMMIT = "0123456789abcdef0123456789abcdef01234567"         # of program.cpp
KEPT = (SETTINGS,)
LIE = " c.effect(Effect::Changed); c.verified(true); return {};"
TCON = "  chip.tcon = 0xFD;\n"                                # of program.cpp, before the start
CHIPS = "IS_HV51 = true, IS_BUILT_FOR_HV51 = true;"
ONE = "wire.chips = {{ADDRESS, static_cast<uint8_t>(IS_HV51 ? 0xFF : 0x7F)}};"


def chip(code):
    """What the chip does by itself before a transfer."""
    return dict(file=PROGRAM, old="    before = chip;\n", new=f"    static int n = 0;\n    {code}\n    before = chip;\n")


def lost(frame, heard):
    """The first transfer with these bytes ends with a timeout. The chip has taken the first `heard` bytes of it."""
    return dict(file=BUS, old="    if (isDead) return result(Status::Error(Err::I2C_ERROR", new=f"""    static int n = 0;
    const std::vector<uint8_t> bytes(tx, tx + txSize);
    if (bytes == std::vector<uint8_t>{{{frame}}} && ++n == 1) wire_.failLater(0, {heard}, Status::Error(Err::I2C_TIMEOUT, "", 263));
    if (isDead) return result(Status::Error(Err::I2C_ERROR""")


def line(code):
    """What the serial line of the ESP32 does."""
    return dict(file=PROGRAM, old="testkit::ProgramPort port;", new=f"struct : testkit::ProgramPort {{ {code} }} port;")


OTHERS = dict(other_devices=[{"addr": f"0x3{digit}", "name": "another MCP45HVX1", "general_call_ok": True} for digit in "DEF"])
FOUR = "wire.chips = {{0x3D, 0x7F}, {0x3E, 0xFF}, {0x3F, 0x7F}};\n  wire.chips.insert(wire.chips.begin(), {ADDRESS, 0xFF});"
HV31 = dict(probe=dict(addr="0x3C", variant="hv31"))
RUNS = [
    # ---------------------------------------------------------------- good boards
    Run("good chip", arguments=KEPT),
    Run("an MCP45HV31", PROGRAM, CHIPS, "IS_HV51 = false, IS_BUILT_FOR_HV51 = false;", bench=HV31, arguments=KEPT),
    Run("the chip at 0x3F", PROGRAM, "ADDRESS = 0x3C;", "ADDRESS = 0x3F;", bench=dict(probe=dict(addr="0x3F", variant="hv51")), arguments=KEPT),
    Run("power-on values at the start", PROGRAM, TCON, "  chip.restart();\n", arguments=KEPT),
    Run("shut down at the start, with the wiper at its end", PROGRAM, TCON, "  chip.tcon = 0xF0, chip.wiper = 0xFF;\n", arguments=KEPT),
    Run("four chips", PROGRAM, ONE, FOUR, bench=OTHERS),
    Run("the other chips stay as they are without --allow-bus", PROGRAM, ONE, FOUR, bench=OTHERS, options=("--allow-setting", "--allow-load"), arguments=KEPT),
    Run("the output stays as it is without --allow-load", **chip('if (chip.wiper != 0x21 || chip.tcon != 0xFD || n) std::fprintf(stderr, "the output has changed\\n");'),
        options=("--allow-setting", "--allow-bus"), arguments=KEPT),
    Run("a half typed wiper max confirm waits", **line('int read() override { static const char* typed = "wiper max confirm"; return *typed ? *typed++ : ProgramPort::read(); }'), arguments=KEPT),
    # ---------------------------------------------------------------- another chip than the plan thinks
    Run("an MCP45HV31 in the socket of an MCP45HV51", PROGRAM, CHIPS, "IS_HV51 = false, IS_BUILT_FOR_HV51 = true;", "wiper"),
    Run("an MCP45HV51 in the socket of an MCP45HV31", PROGRAM, CHIPS, "IS_HV51 = true, IS_BUILT_FOR_HV51 = false;", "steps", bench=HV31),
    Run("the firmware is for the other part", PROGRAM, CHIPS, "IS_HV51 = true, IS_BUILT_FOR_HV51 = false;", "chip"),
    Run("the firmware starts with another chip", PROGRAM, ONE, FOUR, "chip", bench=dict(probe=dict(addr="0x3D", variant="hv51"))),
    Run("devices that the bench file does not name", PROGRAM, ONE, FOUR, "bus", arguments=(SETTINGS, "no other chip may change")),
    # ---------------------------------------------------------------- the console says something that is not true
    Run("wiper writes nothing", CONSOLE, "Result moveWiper(Call& c, uint8_t code) {", f"Result moveWiper(Call& c, uint8_t code) {{{LIE}", "readback"),
    Run("tcon writes nothing", CONSOLE, "Result setTcon(Call& c) {", f"Result setTcon(Call& c) {{{LIE}", "terminals"),
    Run("off writes nothing", CONSOLE, "Result off(Call& c) {", f"Result off(Call& c) {{{LIE}", "readback"),
    Run("off needs a started driver", CONSOLE, "  if (chip().isInitialized()) {\n    s = chip().writeTcon(OPEN);", "  if (true) {\n    s = chip().writeTcon(OPEN);", "absent"),
    Run("set leaves the terminals open", CONSOLE, "return s.ok() ? leads(chip().writeTcon(to.tcon), to) : s;", "return s;", "restore"),
    Run("gc inc writes nothing", CONSOLE, "Result callIncrement(Call& c) {", f"Result callIncrement(Call& c) {{{LIE}", "general_call"),
    Run("mode without a confirm", CONSOLE, 'Class::Load, "output", "All on, only B-W, only A-W, W open, shutdown", setMode).change(OUTPUT)', 'Class::Setting, "output", "All on, only B-W, only A-W, W open, shutdown", setMode)', "help"),
    Run("term a switches W", CONSOLE, "TERMINALS[] = {mcp::Terminal::A, mcp::Terminal::W, mcp::Terminal::B};\nconstexpr uint8_t TERMINAL_BITS[] = {cmd::TCON_R0A, cmd::TCON_R0W,",
        "TERMINALS[] = {mcp::Terminal::W, mcp::Terminal::A, mcp::Terminal::B};\nconstexpr uint8_t TERMINAL_BITS[] = {cmd::TCON_R0W, cmd::TCON_R0A,", "terminals"),
    Run("frac has another scale", CONSOLE, "static_cast<float>(c.integer(0)) / 10000;", "static_cast<float>(c.integer(0)) / 10100;", "wiper"),
    Run("the two resistances are exchanged", CONSOLE, "round(Driver::resistanceBToWOhms(code,", "round(Driver::resistanceAToWOhms(code,", "read"),
    Run("read shows another mode", CONSOLE, '  if (tcon == OPEN) return "open";\n', "", "off"),
    Run("invalidate does nothing", CONSOLE, "return answer(chip().invalidateDeviceState());", "return {};", "driver"),
    Run("rab takes effect at once", CONSOLE, "  app->resistance = RESISTANCE_OPTIONS[c.choice(0)];\n", "  app->resistance = RESISTANCE_OPTIONS[c.choice(0)];\n  init(c);\n", "resistance"),
    Run("selftest does not put back", CONSOLE, "  if (s.ok()) s = runChecks(c, WRITE_CHECKS, before);\n  putBack(c, before);", "  if (s.ok()) s = runChecks(c, WRITE_CHECKS, before);\n  c.restored(true);", "restore"),
    Run("stress takes one sample less", CONSOLE, "for (uint32_t i = 0; i < count && c.keepGoing(); ++i) {", "for (uint32_t i = 1; i < count && c.keepGoing(); ++i) {", "value"),
    Run("stress mix does not stop", CONSOLE, "i < count && s.ok() && c.keepGoing(); ++i) {", "i < count && s.ok() && (c.keepGoing(), true); ++i) {", "no_done"),
    # ---------------------------------------------------------------- the chip does something wrong
    Run("the bit of B is stuck", MODEL, "tcon = data[i] | 0xF0;", "tcon = data[i] | 0xF1;", "off"),
    Run("a step is two places", MODEL, "if (wiper < max) ++wiper;", "if (wiper < max) wiper += wiper + 1 < max ? 2 : 1;", "steps"),
    Run("the steps do not stop at the end", MODEL, "if (wiper < max) ++wiper;", "++wiper;", "steps"),
    Run("no answer to a General Call", MODEL, "(addr != 0x00 && chip.address != addr)", "chip.address != addr", "general_call"),
    Run("the chip starts again during stress", **chip("if (chip.wiper == 85 && chip.tcon == OPEN && ++n == 100) chip.restart();"), found_by="long", is_short=True, arguments=KEPT),
    Run("the chip starts again at the end of a cycle", **chip("if (chip.wiper == 230 && chip.tcon == OPEN && ++n == 207) chip.restart();"), found_by="long", is_short=True, arguments=KEPT),
    Run("nothing can be put back", BUS, "    if (isDead) return result(Status::Error(Err::I2C_ERROR", "    if (isDead || (wire_.chips[0].wiper == 42 && !rxSize)) return result(Status::Error(Err::I2C_ERROR", "restore"),
    Run("a transfer takes 6 s", **chip("if (chip.wiper == 85 && ++n == 9) std::this_thread::sleep_for(std::chrono::seconds(6));"), found_by="no_done"),
    # ---------------------------------------------------------------- one transfer is lost, before or after the chip has taken it
    *(Run(f"{name} is lost {when} it takes effect", **lost(frame, heard), found_by=case, is_short=True, arguments=KEPT)
      for when, heard in (("before", 0), ("after", 64)) for name, frame, case in (
          ("the first off", "0x40, 0xF8", "off"), ("a wiper write", "0x00, 42", "wiper"), ("a step", "0x08, 0x08", "steps"), ("a terminal write", "0x40, 0xFB", "terminals"),
          ("the first old wiper value that goes back", "0x00, 0x21", "off"), ("the first old TCON value that goes back", "0x40, 0xFD", "off"),
          ("a write of the self-test", "0x04, 0x40, 0xF8, 0x00, 42, 0x08", "selftest"), ("a write of stress mix", "0x40, 0xF8, 0x00, 70", "cancel_mix"), ("a General Call", "0xC0, 0xF9", "general_call"))),
    # ---------------------------------------------------------------- the ESP32 or the line does something wrong
    Run("the ESP32 starts again", PROGRAM, "  port.run([&] {\n    console.poll();", """  while (bus.transfers < 900) console.poll();
  Mcp45hvx1Console second({port, bus, console.board.commit, "clean", ADDRESS, console.board.resolution});
  second.start();
  port.run([&] {
    second.poll();""", "restart"),
    Run("a byte is lost", **line("""size_t sent = 0;
    size_t write(const char* data, size_t size) override {
      const bool loses = sent < 60000 && (sent += size) >= 60000;
      return ProgramPort::write(data, size - loses) + loses;
    }"""), found_by="stream"),
    Run("the firmware is from another commit", PROGRAM, '"0123456789abcdef', '"1123456789abcdef', "identity"),
    # ---------------------------------------------------------------- what happens after the answer to a command
    Run("Ctrl+C after a wiper write", stop=("ctrl_c", "wiper 42 confirm"), arguments=KEPT),
    Run("Ctrl+C while B and W are connected", stop=("ctrl_c", "mode bw confirm"), arguments=KEPT),
    Run("Ctrl+C with another resistance", stop=("ctrl_c", "init"), arguments=KEPT),
    Run("port lost after a raw write", stop=("port_lost", "wreg 0 0x2A confirm"), arguments=KEPT),
    Run("port lost after a General Call", stop=("port_lost", "gc wiper 42 confirm"), arguments=KEPT),
    Run("runner killed after a wiper write", stop=("restore-from", "wiper 85 confirm"), arguments=KEPT),
    Run("runner killed during a shutdown", stop=("restore-from", "shutdown on confirm"), arguments=KEPT),
    Run("runner killed while it only reads", stop=("release", "selftest"), arguments=KEPT),
]

if __name__ == "__main__":
    sys.exit(main(ROOT, "tools/run_mcp45hvx1_hil.py", "docs/hil/bench.example.json", RUNS, COMMIT, options=("--full", "--soak-cycles", "2"),
                  sources=["src/MCP45HVX1.cpp", "examples/common/testkit/testkit_console.cpp", CONSOLE, PROGRAM],
                  flags=["-std=c++17", "-O1", "-Wall", "-Wextra", "-Iinclude", "-Iexamples", "-Iexamples/common/testkit"],
                  never_sent=["command color <on|off>", "command defaults -"], args=sys.argv[1:]))
