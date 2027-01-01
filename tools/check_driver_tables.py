#!/usr/bin/env python3
"""Compare the driver tables with the code.

1. Every constant of CommandTable.h has a literal row in the native test.
2. The header table of writing calls names exactly the calls that write.
3. Every chip function of the data sheet has its README row. Each row names
   existing calls or says why there is none, and the rows together name every
   public call except the ones that belong to the driver alone.
4. Every declared call has a definition.
5. The console of the examples uses every public call, or one that does the same.

The check then breaks its own input in memory. Each fault must be found.
"""
from __future__ import annotations

import collections
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[1]
HEADER = "include/MCP45HVX1/MCP45HVX1.h"
SOURCE = "src/MCP45HVX1.cpp"
TEST = "test/test_driver/test_chip_model.cpp"
CONSOLE = "examples/common/Mcp45hvx1Console.cpp"
CONSTANT_RE = re.compile(r"^static constexpr (?:uint8_t|size_t) (\w+)\s*=", re.MULTILINE)
ROW_RE = re.compile(r'^\s*CONSTANT\((\w+), (?:0x[0-9A-F]+|\d+)U, "[^"]+"\)', re.MULTILINE)
DEFINITION_RE = re.compile(
    r"^[\w:]+ MCP45HVX1::(\w+)\([^;{]*?\)(?: const)? \{\n(.*?)^\}", re.MULTILINE | re.DOTALL
)
INLINE_RE = re.compile(r"\b(\w+)\([^;{}]*\)(?: const)?\s*\{([^{}]*)\}")
DECLARATION_RE = re.compile(r"(?<!:)\b(\w+)\([^;{}()]*\)(?: const)?\s*;")
CALL_RE = re.compile(r"\b(\w+)\s*\(")
NAME_RE = re.compile(r"(\w+)\(\)")
START_RE = re.compile(r"_startStepJob\(JobType|_startJob\(JobType::\w+, true,")

# DS20005304B, read independently of the README: section and function with a
# call that must stand in the row. None: the driver has no call for it.
CHIP_FUNCTIONS = {
    "§4.2.1 Power-on reset": "begin",
    "§4.2.2 Brown-out reset under a running host": "invalidateDeviceState",
    "§4.3.1.1 SHDN pin": None,
    "§4.3.1.2 TCON": "writeTcon",
    "§4.3.2 WLAT pin": None,
    "§4.4.1 Reserved addresses 01h to 03h and 05h to 0Fh": None,
    "§5.1 Resistance of a code and of a step": "resistanceBToWOhms",
    "§5.3 Terminal current limit": "maxTerminalCurrentMilliAmps",
    "§6.2.4 Four addresses": "begin",
    "§6.2.6 High-speed mode": None,
    "§6.2.7 General Call": "generalCallWriteWiper",
    "§6.2.7 Hardware General Call": None,
    "§7.4.1 Single write": "writeWiper",
    "§7.4.2 Continuous writes": "sendCommands",
    "§7.5.1 Read of the last address": "readLastAddress",
    "§7.5.1.1 Random read": "readRegister",
    "§7.5.2 Continuous reads": "readContinuous",
    "§7.6 Increment": "incrementWiper",
    "§7.6 Read command behind other commands in one transfer": None,
    "§7.7 Decrement": "decrementWiper",
    "§8.2 Software reset of the interface": "resetI2cState",
}

# Calls about the driver itself: no function of the chip, so no row.
DRIVER_CALLS = set("""
    codeFromFraction fractionFromCode maxWiperCode defaultWiperCode sanitizeTcon getDeviceInfo
    siliconErrataInfo getConfig getSettings isInitialized isOnline state driverState lastOkMs
    lastErrorMs lastError consecutiveFailures totalFailures totalSuccess hardwareStateUncertain
    hardwareStateUncertainError end probe pollJob getJobSnapshot jobActive
""".split())

# Calls that the console does not use, and the one that shows the same.
SAME_IN_CONSOLE = {
    "state": "getSettings", "driverState": "getSettings", "lastOkMs": "getSettings",
    "lastErrorMs": "getSettings", "lastError": "getSettings", "consecutiveFailures": "getSettings",
    "hardwareStateUncertain": "getSettings", "hardwareStateUncertainError": "getSettings",
    "jobActive": "pollJob", "maxWiperCode": "getDeviceInfo", "defaultWiperCode": "getDeviceInfo",
    "nominalResistanceOhms": "getDeviceInfo", "stepResistanceOhms": "getDeviceInfo",
    "maxTerminalCurrentMilliAmps": "getDeviceInfo", "readTerminalStatus": "getTerminalMode",
    "resetToDefaults": "restorePowerOnDefaults", "sanitizeTcon": "writeTcon",
}
# The errata are in docs/DEVICE_REFERENCE.md, and end() sends nothing.
NOT_IN_CONSOLE = {"siliconErrataInfo", "end"}

texts: dict[str, str] = {}


class CheckFailed(Exception):
    pass


def read(path: str) -> str:
    if path not in texts:
        texts[path] = (ROOT / path).read_text(encoding="utf-8")
    return texts[path]


def without_comments(text: str) -> str:
    # A message such as "begin() not called" is not a call.
    return re.sub(r'//[^\n]*|"[^"\n]*"', "", text)


def fail(message: str) -> None:
    raise CheckFailed(message)


def compare(what: str, expected: set[str], found: set[str]) -> None:
    if expected != found:
        fail(f"{what}: missing {sorted(expected - found)}, unknown {sorted(found - expected)}")


def check_constants() -> int:
    constants = CONSTANT_RE.findall(read("include/MCP45HVX1/CommandTable.h"))
    rows = ROW_RE.findall(read(TEST))
    if not constants or len(rows) != len(set(rows)):
        fail("no constants found or a constant has two rows")
    compare("constants in the test table", set(constants), set(rows))
    return len(rows)


def public_calls() -> tuple[set[str], str]:
    text = read(HEADER)
    start = text.index("\nclass MCP45HVX1 {")
    code = without_comments(text[start:text.index("\nprivate:", start)])
    declared = set(re.findall(r"\b(\w+)\([^;{]*\)(?: const)?\s*(?:;|\{)", code))
    return declared - {"MCP45HVX1", "deprecated"}, code


def writing_calls(public: set[str], header_code: str) -> set[str]:
    bodies: dict[str, str] = {}
    for name, body in DEFINITION_RE.findall(without_comments(read(SOURCE))):
        bodies[name] = bodies.get(name, "") + body
    for name, body in INLINE_RE.findall(header_code):
        bodies.setdefault(name, body)
    writers = {name for name, body in bodies.items() if "_config.i2cWrite(" in body}
    if not writers:
        fail("no write callback found in the driver source")
    while True:
        more = {
            name for name, body in bodies.items()
            if name not in writers and writers & set(CALL_RE.findall(body))
        }
        if not more:
            break
        writers |= more
    # A start call writes nothing itself, but it decides what pollJob() writes.
    return (writers | {name for name, body in bodies.items() if START_RE.search(body)}) & public


def check_writers(public: set[str], header_code: str) -> int:
    rows = re.findall(r"^/// \| (.+?) \| .+? \| .+? \|$", read(HEADER), re.MULTILINE)
    listed = [name for row in rows for name in NAME_RE.findall(row)]
    compare("writing calls in the header table", writing_calls(public, header_code), set(listed))
    if len(listed) != len(set(listed)):
        fail("a writing call has two rows")
    return len(listed)


def check_chip_functions(public: set[str]) -> int:
    section = read("README.md").split("\n## Chip Functions\n", 1)
    if len(section) != 2:
        fail("README has no chip function table")
    rows = re.findall(r"^\| (§\S+) \| (.+?) \| (.+?) \|$", section[1].split("\n## ", 1)[0],
                      re.MULTILINE)
    found = [f"{place} {re.split('[,:]', function)[0]}" for place, function, _ in rows]
    compare("chip functions in the README", set(CHIP_FUNCTIONS), set(found))
    if len(found) != len(CHIP_FUNCTIONS):
        fail("a chip function has two rows")
    used: set[str] = set()
    for key, (place, function, calls) in zip(found, rows):
        names = set(NAME_RE.findall(calls))
        if CHIP_FUNCTIONS[key] is not None and CHIP_FUNCTIONS[key] not in names:
            fail(f"{key}: {CHIP_FUNCTIONS[key]}() is missing")
        if names - public:
            fail(f"{place} {function}: unknown calls {sorted(names - public)}")
        if bool(names) == calls.startswith("No call: "):
            fail(f"{place} {function}: needs either a call or a reason")
        used |= names
    compare("calls in the chip function table", public - DRIVER_CALLS, used)
    return len(rows)


def check_definitions() -> int:
    text = without_comments(read(HEADER))
    text = re.sub(r"\{[^{}]*\}", "{}", text[text.index("\nclass MCP45HVX1 {"):])
    declared = collections.Counter(DECLARATION_RE.findall(text))
    defined = collections.Counter(
        name for name, _ in DEFINITION_RE.findall(without_comments(read(SOURCE))))
    if not declared or declared - defined:
        fail(f"declared without a definition: {sorted(declared - defined)}")
    return sum(declared.values())


def check_console(public: set[str]) -> int:
    used = set(re.findall(r"(?:chip\(\)\.|Driver::)(\w+)", without_comments(read(CONSOLE))))
    compare("public calls in the console", public - NOT_IN_CONSOLE, used | {
        name for name, other in SAME_IN_CONSOLE.items() if other in used})
    return len(used)


def check_all() -> str:
    public, header_code = public_calls()
    constants = check_constants()
    writers = check_writers(public, header_code)
    functions = check_chip_functions(public)
    definitions = check_definitions()
    calls = check_console(public)
    return (f"{constants} constants, {writers} writing calls, {functions} chip functions, "
            f"{definitions} definitions, {calls} calls in the console")


def must_find(path: str, old: str, new: str, message: str) -> None:
    original = read(path)
    broken = re.sub(old, lambda _: new, original, count=1, flags=re.MULTILINE)
    if broken == original:
        fail(f"negative control changed nothing: {old}")
    texts[path] = broken
    try:
        check_all()
    except CheckFailed as error:
        if message not in str(error):
            fail(f"negative control for '{message}' found something else: {error}")
    else:
        fail(f"negative control not found: {message}")
    finally:
        texts[path] = original


def main() -> int:
    continuous_row = r"^\| §7\.5\.2 .*\n"
    try:
        summary = check_all()
        must_find("README.md", continuous_row, "", "missing ['§7.5.2 Continuous reads']")
        must_find("README.md", continuous_row, "| §4.3.2 | WLAT pin | No call: twice. |\n",
                  "missing ['§7.5.2 Continuous reads']")
        must_find("README.md", continuous_row, "| §7.5.2 | Continuous reads | `probe()` |\n",
                  "readContinuous() is missing")
        must_find("README.md", r"`decodeTcon\(\)`", "`noSuchCall()`", "['noSuchCall']")
        must_find("README.md", r"No call: the pin belongs to the board\. It", "It",
                  "needs either a call or a reason")
        must_find("README.md", r"No call: the pin belongs to the board\. It", "No call: `probe()`. It",
                  "needs either a call or a reason")
        must_find("README.md", r", `getSoftwareShutdown\(\)`", "", "missing ['getSoftwareShutdown']")
        must_find("README.md", r"(?<=Read of the last address \| )", "`state()`, ",
                  "unknown ['state']")
        must_find(TEST, r"^ *CONSTANT\(TCON_R0HW, .*\n", "", "missing ['TCON_R0HW']")
        must_find(HEADER, r"^/// \| writeRegister\(\) .*\n", "", "missing ['writeRegister']")
        must_find(HEADER, r", startSetWiperJob\(\)", "", "missing ['startSetWiperJob']")
        must_find(HEADER, r"^/// \| writeRegister\(\)", "/// | writeRegister(), writeTcon()",
                  "two rows")
        must_find(HEADER, r"^/// \| begin\(\)", "/// | begin(), recover()", "unknown ['recover']")
        must_find(CONSOLE, r"chip\(\)\.invalidateDeviceState\(\)", "Status::Ok()",
                  "missing ['invalidateDeviceState']")
        must_find(CONSOLE, r"chip\(\)\.getTerminalMode\(", "chip().getSoftwareShutdown(",
                  "missing ['getTerminalMode', 'readTerminalStatus']")
        must_find(SOURCE, r"^Status MCP45HVX1::readContinuous\(", "Status MCP45HVX1::other(",
                  "definition: ['readContinuous']")
    except CheckFailed as error:
        print(f"Driver table check FAILED: {error}")
        return 1
    print(f"Driver table check PASSED: {summary}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
