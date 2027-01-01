#!/usr/bin/env python3
"""Rules of the examples that no compiler sees.

The table of the console proves its commands at compile time, the test test_console runs them.
"""
from __future__ import annotations

import configparser
import pathlib
import re
import sys

from contract_common import strip_non_code

ROOT = pathlib.Path(__file__).resolve().parents[1]
ARDUINO_MAIN = "examples/01_basic_bringup_cli/main.cpp"
IDF_MAIN = "examples/esp_idf/basic/main/main.cpp"
DOCS = ("README.md", "examples/README.md", "docs/IDF_PORT.md", "docs/MCP45HVX1_API_CONTRACT.md",
        "docs/MCP45HVX1_RELEASE_CHECKLIST.md")
# The shared parts in testkit/ are the only code that touches Wire, i2c_master.h or a serial port.
OWN_TRANSPORT = r"\bWire\.(?!h>)|TwoWire|endTransmission|i2c_master|driver/i2c|Serial\.(?:read|available)|fgets"
OPEN_WORK = r"(?i)\b(TODO|FIXME|placeholder|stub|not implemented|coming soon|TBD|NYI|dummy)\b"


def fail(msg: str) -> None:
    print(f"CLI contract FAILED: {msg}")
    raise SystemExit(1)


def read(name: str) -> str:
    path = ROOT / name
    if not path.is_file():
        fail(f"missing {name}")
    return path.read_text(encoding="utf-8")


def main() -> int:
    for path in (ROOT / "examples").rglob("*"):
        if "testkit" in path.parts or path.suffix not in (".cpp", ".h"):
            continue
        name = path.relative_to(ROOT).as_posix()
        code = strip_non_code(read(name))
        if found := re.search(OWN_TRANSPORT, code):
            fail(f"{name} must use the shared bus and port, not {found.group()!r}")
        if re.search(r"while\s*\(\s*!\s*Serial", code):
            fail(f"{name} must not wait for Serial: on the ESP32-S2 it stays false without DTR")
        if found := re.search(OPEN_WORK, read(name)):
            fail(f"{name} has a mark of open work: {found.group()!r}")

    for name in (ARDUINO_MAIN, IDF_MAIN):
        text = read(name)
        for token in ("Mcp45hvx1Console console({port, bus, MCP45HVX1::GIT_COMMIT, MCP45HVX1::GIT_STATUS,",
                      "console.start();", "console.poll();"):
            if token not in text:
                fail(f"{name} must run the shared console: {token!r}")
        if len(text.splitlines()) > 40:
            fail(f"{name} must stay thin, commands belong into Mcp45hvx1Console.cpp")

    # DTR only with TinyUSB, which sends nothing without it. For all others DTR and RTS select reset and boot mode.
    config = configparser.ConfigParser(inline_comment_prefixes=(";",))
    config.read_string(read("platformio.ini"))
    if (config["env"]["monitor_rts"], config["env"]["monitor_dtr"], config["env"]["monitor_eol"]) != ("0", "0", "LF"):
        fail("[env] must have monitor_rts = 0, monitor_dtr = 0 and monitor_eol = LF")
    for section in config.sections():
        if not section.startswith("env:"):
            continue
        env = config[section]
        if env.get("monitor_rts", "0") != "0" or env.get("monitor_eol", "LF") != "LF":
            fail(f"[{section}] must not change monitor_rts or monitor_eol")
        if (env.get("monitor_dtr", "0") == "1") != ("ARDUINO_USB_MODE=0" in env.get("build_flags", "")):
            fail(f"[{section}] needs monitor_dtr = 1 with ARDUINO_USB_MODE=0, and only then")

    for name in DOCS:
        if found := re.search(OPEN_WORK, read(name)):
            fail(f"{name} has a mark of open work: {found.group()!r}")
    # What a reader must know before the first command.
    for token in ("It is a diagnostic tool, not a production bus manager",
                  "does not include a shared-bus mutex",
                  "The chip has no identity"):
        if token not in " ".join(read("README.md").split()):
            fail(f"README must say: {token!r}")

    print("CLI contract PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
