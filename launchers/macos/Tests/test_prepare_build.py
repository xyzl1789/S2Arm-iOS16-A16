# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
import contextlib
import io
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "launchers/macos"))

import build_app  # noqa: E402
import prepare_build  # noqa: E402
import toolchain  # noqa: E402


class PrepareBuildTest(unittest.TestCase):
    def setUp(self):
        stack = self.enterContext(contextlib.ExitStack())
        self.cache = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        stack.enter_context(mock.patch.dict(os.environ, S2A_TZDATA_CACHE=str(self.cache)))
        stack.enter_context(mock.patch.object(prepare_build, "rows", []))
        for name in ("check_dotnet", "check_brew", "check_cargo", "prepare_rewriter_deps"):
            stack.enter_context(mock.patch.object(prepare_build, name))
        stack.enter_context(mock.patch.object(prepare_build.platform, "system", return_value="Darwin"))
        stack.enter_context(mock.patch.object(prepare_build.platform, "machine", return_value="arm64"))

    def check(self, selected=None, missing_sdk=None, tvos_version=None):
        newest = "/Applications/NewXcode.app/Contents/Developer"
        pins = dict(re.findall(r"^(IPHONEOS|TVOS)_SDK_MAJOR=(\d+)$", (ROOT / "tools/toolchain.env").read_text(), re.M))
        versions = {"iphoneos": f"{pins['IPHONEOS']}.0", "appletvos": tvos_version or f"{pins['TVOS']}.0", "macosx": "27.0"}
        run = subprocess.run

        def probe(args, **kwargs):
            if args[0] == "xcrun":
                if args[2] == missing_sdk:
                    return subprocess.CompletedProcess(args, 1, "", "SDK not installed")
                return subprocess.CompletedProcess(args, 0, versions[args[2]] + "\n", "")
            return run(args, **kwargs)

        output = io.StringIO()
        argv = ["prepare_build.py", "--check", "--venv", str(self.cache / "venv")]
        with contextlib.redirect_stdout(output), mock.patch.object(sys, "argv", argv), \
                mock.patch.object(prepare_build, "check_brew", return_value="/opt/homebrew/bin/brew"), \
                mock.patch.object(prepare_build, "check_xcode", return_value=selected or newest), \
                mock.patch.object(toolchain, "detect_xcode", return_value=newest), \
                mock.patch.object(build_app.subprocess, "run", side_effect=probe):
            rc = prepare_build.main()
        return rc, output.getvalue()

    def test_empty_tzdata_cache_is_not_ready(self):
        rc, output = self.check()
        self.assertEqual(rc, 1)
        self.assertIn("缺少钉版时区源码", output)
        self.assertIn("make_tzdata.sh --prepare-sources", output)
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_release_xcode_checks_latest_and_sdks(self):
        for selected, missing_sdk, expected in (
                ("/Applications/OldXcode.app/Contents/Developer", None, "发版要用装着的最新 Xcode"),
                (None, "appletvos", "tvOS SDK"),
                (None, "macosx", "macOS SDK")):
            with self.subTest(selected=selected, missing_sdk=missing_sdk):
                rc, output = self.check(selected, missing_sdk)
                self.assertEqual(rc, 1)
                self.assertIn("✗ 发版 Xcode / SDK：", output)
                self.assertIn(expected, output)

    def test_tvos_sdk_must_match_shell_major_pin(self):
        _, output = self.check(tvos_version="999.0")
        self.assertIn("✗ 发版 Xcode / SDK：tvOS SDK 主版本为 999", output)
        self.assertIn("TVOS_SDK_MAJOR", output)

    def test_missing_venv_check_does_not_prepare_python_without_brew(self):
        with mock.patch.object(prepare_build.runtime_sources, "python") as install_python:
            prepare_build.prepare_venv(self.cache / "venv", brew=None, check_only=True)
        install_python.assert_not_called()
        self.assertIn(("构建 venv", False), [r[:2] for r in prepare_build.rows])

    def test_gmake_uses_the_same_override_as_shell_build(self):
        make = self.cache / "make"
        make.write_text("#!/bin/sh\nprintf '%s\\n' 'GNU Make 4.4.1'\n")
        make.chmod(0o755)
        with mock.patch.dict(os.environ, S2A_GMAKE=str(make)):
            _, output = self.check()
        self.assertIn(f"✓ GNU Make 4：{make}", output)

        with mock.patch.dict(os.environ, S2A_GMAKE="/nonexistent/gmake"):
            _, output = self.check()
        self.assertIn("✗ GNU Make 4：", output)
        self.assertIn("S2A_GMAKE", output)
