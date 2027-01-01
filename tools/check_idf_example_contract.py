#!/usr/bin/env python3
"""The ESP-IDF example runs the shared console without Arduino, its settings open the right port, and CI builds it."""
from __future__ import annotations

import pathlib
import re
import sys

from contract_common import strip_non_code

ROOT = pathlib.Path(__file__).resolve().parents[1]
EXAMPLE = "examples/esp_idf/basic"
SHARED_SOURCES = ("Mcp45hvx1Console.cpp", "testkit/testkit_console.cpp")
NO_ARDUINO = (f"{EXAMPLE}/main/main.cpp", "examples/common/Mcp45hvx1Console.cpp", "examples/common/Mcp45hvx1Console.h",
              "examples/common/Mcp45hvx1Bus.h", "examples/common/BoardConfig.h")
ARDUINO_RE = re.compile(r"Arduino\.h|Wire\.h|\b(?:TwoWire|String|Serial|ArduinoCompat|IdfArduinoCompat|Print)\b|\b(?:millis|delay)\(")
SETTINGS = {
    "sdkconfig.defaults": ("CONFIG_ESP_CONSOLE_USB_CDC_RX_BUF_SIZE=256", "CONFIG_ESP_MAIN_TASK_STACK_SIZE=6144"),
    "sdkconfig.defaults.esp32s2": ("CONFIG_ESP_CONSOLE_USB_CDC=y",),
    "sdkconfig.defaults.esp32s3": ("CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y",),
}
CI = ("workflow_dispatch:", "idf-build:", "uses: espressif/esp-idf-ci-action@v1", "target: ${{ matrix.target }}",
      f"path: {EXAMPLE}", "command: idf.py set-target ${{ matrix.target }} build", "esp32s3", "esp32s2", "v5.5.5", "v6.1")


def fail(msg: str) -> None:
    print(f"IDF example contract FAILED: {msg}")
    raise SystemExit(1)


def read(name: str) -> str:
    path = ROOT / name
    if not path.is_file():
        fail(f"missing {name}")
    return path.read_text(encoding="utf-8")


def require_token(name: str, token: str) -> None:
    if token not in read(name):
        fail(f"{name} missing token '{token}'")


def main() -> int:
    read("CMakeLists.txt")
    read(f"{EXAMPLE}/CMakeLists.txt")
    require_token(f"{EXAMPLE}/main/main.cpp", 'extern "C" void app_main()')

    for name in NO_ARDUINO:
        # The names of header files are literals, so the lines with #include are looked at as they are.
        text = read(name)
        code = strip_non_code(text) + "".join(re.findall(r"^\s*#\s*include.*$", text, re.MULTILINE))
        if found := ARDUINO_RE.search(code):
            fail(f"{name} contains Arduino token '{found.group()}'")

    cmake = f"{EXAMPLE}/main/CMakeLists.txt"
    require_token(cmake, 'set(common "../../../common")')
    for source in SHARED_SOURCES:
        require_token(cmake, f'"${{common}}/{source}"')
    require_token(cmake, 'include("${common}/testkit/testkit_git.cmake")')
    require_token(cmake, "testkit_git(${COMPONENT_LIB} MCP45HVX1)")
    for name, lines in SETTINGS.items():
        for line in lines:
            require_token(f"{EXAMPLE}/{name}", line)

    for token in CI:
        require_token(".github/workflows/ci.yml", token)
    for token in ("esp32s2", "esp32s3", 'idf: ">=5.5.5"'):
        require_token("idf_component.yml", token)

    print("IDF example contract PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
