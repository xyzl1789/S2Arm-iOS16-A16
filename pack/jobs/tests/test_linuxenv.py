# SPDX-License-Identifier: Apache-2.0
"""linuxenv.py：Linux 只出安卓包，环境检查没有 Metal / iOS 壳项；缺字体挡、zstd 版本不符只提示。期望按规则手写。"""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import linuxenv


def _fonts(root, n):
    (root / "fonts").mkdir()
    for i in range(n):
        (root / f"fonts/{i}.bfttf").write_bytes(b"x")


class LinuxEnv(unittest.TestCase):
    def _check(self, root, **request):
        host = mock.patch.multiple(linuxenv.platform, system=mock.DEFAULT, machine=mock.DEFAULT)
        with host as p, mock.patch.dict(os.environ, {"S2A_FONTS": str(root / "fonts")}, clear=False):
            p["system"].return_value, p["machine"].return_value = "Linux", "x86_64"
            return linuxenv.check({"targetDir": str(root), **request})

    def test_no_apple_toolchain_items(self):
        # Linux 不出 iPhone / iPad / Apple TV 包：报告里不该出现 Metal、Darling、iOS 壳任何一项
        with tempfile.TemporaryDirectory() as t:
            root = Path(t); _fonts(root, 7)
            ids = {c["id"] for c in self._check(root)["checks"]}
        self.assertEqual(ids & {"metal", "darling", "shell"}, set())

    def test_complete_layout_is_ready(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t); _fonts(root, 7)
            report = self._check(root)
        self.assertTrue(report["ready"], report)

    def test_missing_fonts_blocks(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t); _fonts(root, 3)
            report = self._check(root)
        by_id = {c["id"]: c for c in report["checks"]}
        self.assertEqual(by_id["fonts"]["status"], "missing")
        self.assertTrue(by_id["fonts"]["blocking"])
        self.assertFalse(report["ready"])

    def test_zstd_mismatch_only_warns(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t); _fonts(root, 7)
            with mock.patch.object(linuxenv.shutil, "which", return_value=None):
                report = self._check(root)
        by_id = {c["id"]: c for c in report["checks"]}
        self.assertEqual(by_id["zstd"]["status"], "mismatch")
        self.assertFalse(by_id["zstd"]["blocking"])
        self.assertTrue(report["ready"])

    def test_non_linux_host_blocks(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t); _fonts(root, 7)
            with mock.patch.object(linuxenv.platform, "system", return_value="Darwin"), \
                 mock.patch.dict(os.environ, {"S2A_FONTS": str(root / "fonts")}, clear=False):
                report = linuxenv.check({"targetDir": str(root)})
        by_id = {c["id"]: c for c in report["checks"]}
        self.assertEqual(by_id["host"]["status"], "mismatch")
        self.assertFalse(report["ready"])


if __name__ == "__main__":
    unittest.main()
