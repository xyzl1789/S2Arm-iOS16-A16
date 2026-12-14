"""extract_nup（pack/jobs/build.py）：Switch 2 导出只有本体、程序却是更新版（pack/ns2_dump.py update_missing 打的 🔴 行）→ 上屏 input_update_missing、
照报那句原因与补法；别的展开失败照原样抛出，不改码。期望值是写进日志的原句本身，不跑被测实现反推。"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build  # noqa: E402
from core import Failure  # noqa: E402

SAID = "这份导出里只有本体、没有更新包，但程序已经是更新版 1.4.3（v720896）：本体那层游戏资源和这一版程序对不上，组出来起局必崩。请在导出工具里把这款连同 1.4.3 更新一起导出（同一个 NUP 里要有更新包），再导入。"


class Ctx:
    engine = Path("/engine")

    def __init__(self, line):
        self.line = line

    def diagnostic(self, *a, **k):
        pass

    def run(self, args, log, env):
        Path(log).write_text("NUP 某某.nup：…\n" + self.line + "\n", encoding="utf-8")
        raise Failure("工具运行失败", code="tool_exit")


class NupUpdateMissing(unittest.TestCase):
    def setUp(self):
        self.saved = (build.source_path, build.reader_program)
        build.source_path = lambda c, p: "/x/游戏.nup"
        build.reader_program = lambda c: "/x/nx_unpack"

    def tearDown(self):
        build.source_path, build.reader_program = self.saved

    def go(self, line):
        with tempfile.TemporaryDirectory() as t:
            pk = [{"format": "nup", "type": "base", "titleId": "0100F2C0115B6000"}]
            with self.assertRaises(Failure) as cm:
                build.extract_nup(Ctx(line), {"name": "某款"}, pk, Path(t) / "x", {}, Path(t))
            return cm.exception

    def test_update_missing_is_reported_as_is(self):
        e = self.go("🔴 游戏.nup：" + SAID)
        self.assertEqual((e.code, str(e)), ("input_update_missing", SAID))

    def test_other_failure_unchanged(self):
        e = self.go("🔴 游戏.nup：第 3 个包保留字段或标志非 0")
        self.assertEqual(e.code, "tool_exit")


if __name__ == "__main__":
    unittest.main()
