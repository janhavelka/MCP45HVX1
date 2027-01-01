#!/usr/bin/env python3
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def run(cmd: list[str]) -> None:
    print("+ " + " ".join(cmd))
    result = subprocess.run(cmd, cwd=ROOT)
    if result.returncode != 0:
        raise SystemExit(result.returncode)


def platformio_command() -> list[str] | None:
    if os.name == "nt":
        wrapper = ROOT / "scripts" / "pio.cmd"
        if not wrapper.is_file():
            raise SystemExit(f"PlatformIO wrapper not found: {wrapper}")
        return [str(wrapper)]
    executable = shutil.which("pio")
    return [executable] if executable else None


def main() -> int:
    python = sys.executable
    run([python, "tools/check_cli_contract.py"])
    run([python, "tools/check_idf_example_contract.py"])
    run([python, "tools/check_core_timing_guard.py"])
    run([python, "tools/testkit/check_copy.py"])
    run([python, "tools/check_driver_tables.py"])
    run([python, "tools/check_generated_artifacts.py"])
    run([python, "tools/test_contract_tools.py"])
    plan = [python, "tools/run_mcp45hvx1_hil.py", "--bench", "docs/hil/bench.example.json", "--dry-run", "--full"]
    run(plan)
    run([*plan, "--soak-seconds", "604800"])
    run([python, "tools/testkit/check_results.py"])
    run([python, "scripts/generate_version.py", "check"])

    if shutil.which("g++"):
        run([
            "g++", "-std=c++17", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Iinclude", "-fsyntax-only",
            "src/MCP45HVX1.cpp", "examples/common/Mcp45hvx1Console.cpp",
            "examples/common/testkit/testkit_console.cpp",
        ])
        run([python, "tools/test_mcp45hvx1_plan.py"])
    else:
        print("SKIP: g++ not found")

    pio = platformio_command()
    if pio:
        run([*pio, "test", "-e", "native", "-e", "native_console"])
        run([*pio, "run", "-e", "esp32s3dev"])
        run([*pio, "run", "-e", "esp32s2dev"])
    else:
        print("SKIP: pio not found")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
