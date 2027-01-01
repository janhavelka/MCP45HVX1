#!/usr/bin/env python3
"""Regression tests for contract diagnostics and non-mutating tool imports."""
from __future__ import annotations

import importlib.util
import io
import pathlib
import os
import runpy
import shutil
import subprocess
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from unittest.mock import patch

import check_cli_contract as cli
import check_core_timing_guard as timing
import check_idf_example_contract as idf
from contract_common import strip_non_code

ROOT = pathlib.Path(__file__).resolve().parents[1]


class ContractToolTests(unittest.TestCase):
    def test_literals_and_comments_cannot_hide_framework_calls(self) -> None:
        sources = (
            'const char* url = "https://x/y"; millis();',
            'const char* pattern = "/*"; Serial.println(1); const char* end = "*/";',
            '// a comment with an unmatched " quote\nmicros();',
            '/* a comment with an unmatched " quote */ delay(1);',
            'auto text = R"tag(" // /* Serial.println(1);)tag"; yield();',
            "auto a = 1'000'000; delayMicroseconds(1); auto b = 2'000;",
            "// don't treat an apostrophe as a character literal\nmillis();",
            'auto text = R"tag(//)tag"; Serial.println(1);',
            'auto text = R"tag(/*)tag"; micros();',
            'auto text = R"tag(")tag"; delay(1);',
            "auto c = '\"'; yield();",
            "auto c = L'\"'; delayMicroseconds(1);",
            "auto c = '\\''; millis();",
            'auto text = "escaped \\" // quote"; Serial.println(1);',
            '/* // */ micros();',
        )
        calls = ("millis", "Serial", "micros", "delay", "yield", "delayMicroseconds",
                 "millis", "Serial", "micros", "delay", "yield", "delayMicroseconds",
                 "millis", "Serial", "micros")
        self.assertEqual(len(sources), len(calls))
        for source, call in zip(sources, calls):
            with self.subTest(call=call):
                code = strip_non_code(source)
                self.assertIn(call, code)
                self.assertEqual(len(source), len(code))
                with tempfile.TemporaryDirectory() as tmp:
                    root = pathlib.Path(tmp)
                    (root / "src").mkdir()
                    (root / "src" / "fault.cpp").write_text(source, encoding="utf-8")
                    output = io.StringIO()
                    with patch.object(timing, "ROOT", root), redirect_stdout(output):
                        self.assertEqual(timing.main(), 1)
                    self.assertIn(call, output.getvalue())

    def test_continued_line_comments_cannot_hide_following_code(self) -> None:
        for newline in ("\n", "\r\n"):
            with self.subTest(newline=repr(newline)):
                source = f'// note \\{newline}"{newline}Serial.println(1);{newline}const char* s = "x";{newline}'
                code = strip_non_code(source)
                self.assertIn("Serial", code)
                self.assertEqual(len(source), len(code))
                self.assertEqual(source.index("Serial"), code.index("Serial"))
                self.assertEqual(source.count("\n"), code.count("\n"))
                with tempfile.TemporaryDirectory() as tmp:
                    root = pathlib.Path(tmp)
                    (root / "src").mkdir()
                    (root / "src/fault.cpp").write_text(source, encoding="utf-8", newline="")
                    with patch.object(timing, "ROOT", root), redirect_stdout(io.StringIO()) as output:
                        self.assertEqual(timing.main(), 1)
                    self.assertIn("Serial", output.getvalue())
                # Continued comment contents must stay hidden, even across two
                # splices; only the call after the comment terminator is code.
                comment = f'// note \\{newline}Serial \\{newline}millis(){newline}micros();'
                code = strip_non_code(comment)
                self.assertNotIn("Serial", code)
                self.assertNotIn("millis", code)
                self.assertIn("micros", code)

    def test_documented_framework_names_and_split_tokens_are_ignored(self) -> None:
        code = strip_non_code('/* Serial millis() */ "micros()"; R"(Wire // delay())";')
        for token in ("Serial", "millis", "micros", "Wire", "delay"):
            self.assertNotIn(token, code)
        self.assertNotIn("millis", strip_non_code("mi/**/llis()"))

    def test_a_broken_example_is_found(self) -> None:
        main = "examples/01_basic_bringup_cli/main.cpp"
        idf_main = "examples/esp_idf/basic/main/main.cpp"
        console = "examples/common/Mcp45hvx1Console.cpp"
        faults = (
            (cli, main, "console.poll();", "", "must run the shared console"),
            (cli, main, "console.start();", "console.start();\n  Wire.begin();", "must use the shared bus"),
            (cli, main, "console.start();", "console.start();\n  while (!Serial) {}", "must not wait for Serial"),
            (cli, console, "namespace {\n", "namespace {\n// TODO later\n", "mark of open work"),
            (cli, "platformio.ini", "monitor_dtr = 1\n", "", "needs monitor_dtr = 1"),
            (cli, "platformio.ini", "monitor_rts = 0\n", "monitor_rts = 1\n", "must have monitor_rts = 0"),
            (cli, "README.md", "does not include a shared-bus mutex", "has a mutex", "README must say"),
            (idf, idf_main, 'extern "C" void app_main()', "void app_main()", "app_main"),
            (idf, idf_main, '#include "BoardConfig.h"', '#include <Arduino.h>', "Arduino token"),
            (idf, console, "namespace {\n", "namespace {\nString name;\n", "Arduino token"),
            (idf, "examples/esp_idf/basic/sdkconfig.defaults.esp32s2", "CONFIG_ESP_CONSOLE_USB_CDC=y", "", "missing token"),
            (idf, ".github/workflows/ci.yml", "v6.1", "v6.0", "missing token"),
            (idf, "idf_component.yml", ">=5.5.5", ">=5.4", "missing token"),
        )
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            for name in ("examples", "docs", ".github"):
                shutil.copytree(ROOT / name, root / name, ignore=shutil.ignore_patterns("*.pdf", "build*", "managed_components"))
            for name in ("README.md", "platformio.ini", "CMakeLists.txt", "idf_component.yml"):
                shutil.copyfile(ROOT / name, root / name)
            for check, name, before, after, message in faults:
                path = root / name
                good = path.read_text(encoding="utf-8")
                self.assertTrue(before in good, f"{name} has no {before!r}")
                path.write_text(good.replace(before, after, 1), encoding="utf-8")
                with self.subTest(name=name, before=before), patch.object(check, "ROOT", root), \
                        redirect_stdout(io.StringIO()) as output:
                    with self.assertRaises(SystemExit):
                        check.main()
                    self.assertIn(message, output.getvalue())
                path.write_text(good, encoding="utf-8")
            for check in (cli, idf):
                with patch.object(check, "ROOT", root), redirect_stdout(io.StringIO()):
                    self.assertEqual(check.main(), 0)


class VersionScriptTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = pathlib.Path(self.temp.name)
        for relative in ("scripts/generate_version.py", "library.json", "Doxyfile",
                         "idf_component.yml", "include/MCP45HVX1/Version.h"):
            destination = self.root / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / relative, destination)
        self.script = self.root / "scripts/generate_version.py"
        self.header = self.root / "include/MCP45HVX1/Version.h"
        self.header.write_text("deliberately stale\n", encoding="utf-8")

    def contents(self) -> dict[str, bytes]:
        return {path.relative_to(self.root).as_posix(): path.read_bytes()
                for path in self.root.rglob("*") if path.is_file() and "__pycache__" not in path.parts}

    def test_import_and_runpy_leave_stale_generated_files_untouched(self) -> None:
        before = self.contents()
        runpy.run_path(str(self.script))
        self.assertEqual(self.contents(), before)
        spec = importlib.util.spec_from_file_location("version_import_test", self.script)
        self.assertIsNotNone(spec)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertEqual(self.contents(), before)

    def git(self, *args: str) -> str:
        # Names of this call only. The folder is a repository of its own and has no signing and no hooks.
        environment = {**os.environ, "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1"}
        return subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@example.invalid", *args],
                              cwd=self.root, env=environment, capture_output=True, text=True, check=True).stdout.strip()

    def test_git_state_is_only_told_when_git_knows_it(self) -> None:
        info = runpy.run_path(str(self.script))["_get_git_info"]
        self.git("init", "-q")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "first")
        commit = self.git("rev-parse", "HEAD")
        self.assertEqual(len(commit), 40)
        self.assertEqual(info(self.root), (commit, "clean"))
        self.assertEqual(info(self.root / "scripts"), ("unknown", "unknown"))  # a library inside of another repository
        self.header.write_text("changed\n", encoding="utf-8")
        self.assertEqual(info(self.root), (commit, "dirty"))
        (self.root / ".git/index").write_bytes(b"damaged")  # git status fails and prints nothing
        self.assertEqual(info(self.root), (commit, "unknown"))

    def test_check_is_read_only_and_sync_preserves_manifest_newline(self) -> None:
        manifest = self.root / "idf_component.yml"
        manifest.write_text("description: Keep me\nversion: 0.0.0\n", encoding="utf-8")
        module = runpy.run_path(str(self.script))
        before = self.contents()
        with redirect_stdout(io.StringIO()):
            self.assertEqual(module["main"](["check"]), 1)
            self.assertEqual(self.contents(), before)
            self.assertEqual(module["main"](["sync"]), 0)
            self.assertEqual(module["main"](["check"]), 0)
        self.assertTrue(manifest.read_bytes().endswith(b"\n"))
        self.assertTrue(manifest.read_text(encoding="utf-8").startswith("description: Keep me\nversion: \""))

    class Environment(dict):
        def __init__(self, extra_scripts: list[str], **values: object) -> None:
            super().__init__(**values)
            self.extra_scripts = extra_scripts

        def Append(self, **values: object) -> None:
            self.update(values)

        def GetProjectOption(self, option: str, default: object = None) -> object:
            return self.extra_scripts if option == "extra_scripts" else default

    def test_scons_loading_still_syncs_and_injects_build_metadata(self) -> None:
        env = self.Environment(["pre:scripts/generate_version.py"], PROJECT_DIR=str(self.root))
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()) as errors:
            runpy.run_path(str(self.script), init_globals={"Import": lambda _: None, "env": env})
        self.assertIn("AUTO-GENERATED", self.header.read_text(encoding="utf-8"))
        self.assertEqual(len(env["CPPDEFINES"]), 5)
        self.assertIn("no post: entry", errors.getvalue())

    def test_scons_pre_and_post_phases_keep_build_metadata_out_of_global_env(self) -> None:
        scripts = ["pre:scripts/generate_version.py", "post:scripts/generate_version.py"]
        env = self.Environment(scripts, PROJECT_DIR=str(self.root))
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()) as errors:
            runpy.run_path(str(self.script), init_globals={"Import": lambda _: None, "env": env})
        self.assertIn("AUTO-GENERATED", self.header.read_text(encoding="utf-8"))
        self.assertNotIn("CPPDEFINES", env)
        self.assertEqual(errors.getvalue(), "")

        projenv = self.Environment(scripts, PROJECT_DIR=str(self.root))
        runpy.run_path(str(self.script),
                       init_globals={"Import": lambda _: None, "env": env, "projenv": projenv})
        self.assertNotIn("CPPDEFINES", env)
        self.assertEqual(len(projenv["CPPDEFINES"]), 5)


if __name__ == "__main__":
    unittest.main()
