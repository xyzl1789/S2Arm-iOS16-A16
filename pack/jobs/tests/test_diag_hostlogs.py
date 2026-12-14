"""拉回的宿主日志按游戏号标明（pack/jobs/diag.py host_log_game / write_host_logs，#2334）：期望手写。
文件名只有起局时刻，多款容器混着各款的往局日志——取「启动上下文」行里「游戏 」后的 16 位十六进制，多行取最后一行（同 runtime/src/sesdiag.c）。"""
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import diag  # noqa: E402


class HostLogGame(unittest.TestCase):
    def setUp(self):
        self.d = Path(tempfile.mkdtemp()); self.addCleanup(shutil.rmtree, self.d, True)

    def log(self, rel, text):
        p = self.d / rel; p.parent.mkdir(parents=True, exist_ok=True); p.write_text(text, encoding="utf-8"); return p

    def test_last_context_line_wins_and_other_mentions_ignored(self):
        p = self.log("logs/host-20261128-113059.log",
                     "[s2a] 游戏库：01008FC00D964000 可玩\n"
                     "[s2a] 启动上下文：/x/launch.json（游戏 ），模块 /m\n"
                     "[s2a] 启动上下文：多款容器选了游戏 0100ad80208a8000（选游戏 3 ms），模块 /m\n"
                     "[dm] [nvn-mtl] shader library stamp: game 01008FC00D964000\n")
        self.assertEqual(diag.host_log_game(p), "0100AD80208A8000")

    def test_no_context_line(self):
        self.assertEqual(diag.host_log_game(self.log("host.log", "[s2a] 起局\n")), "")
        self.assertEqual(diag.host_log_game(self.d / "missing.log"), "")

    def test_index_file(self):
        self.log("host.log", "[s2a] 启动上下文：/a.json（游戏 01008FC00D964000 构建 1），模块 /m\n")
        self.log("logs/host-20261128-113059.log", "[s2a] 启动上下文：多款容器选了游戏 0100AD80208A8000（选游戏 3 ms）\n")
        self.log("logs/host-20261128-090000.log", "[s2a] 起局\n")
        self.log("logs/unpack.log", "x\n")
        self.assertEqual(diag.write_host_logs(self.d), 3)
        self.assertEqual((self.d / diag.HOST_LOGS).read_text(encoding="utf-8"),
                         "log\tprogram_id\n"
                         "host.log\t01008FC00D964000\n"
                         "logs/host-20261128-090000.log\t-\n"
                         "logs/host-20261128-113059.log\t0100AD80208A8000\n")

    def test_no_logs_no_index(self):
        self.assertEqual(diag.write_host_logs(self.d), 0)
        self.assertFalse((self.d / diag.HOST_LOGS).exists())


if __name__ == "__main__":
    unittest.main()
