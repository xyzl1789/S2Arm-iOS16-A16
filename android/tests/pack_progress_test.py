#!/usr/bin/env python3
"""「打安卓包」这一步的进度（12-05）：第一次出安卓包时这一步开头 6–15 秒整单进度不动。
  make_pack.py 拷资源 + 算摘要报字节计数「打包游戏资源」：拷贝、算摘要各读一遍，总数 = 包里 index.tsv 各行字节数之和 × 2（没有缓存时），
  拷贝拷完报一次（filecopy.copy_file progress，普通复制照旧系统整份复制）、算摘要按块报；改写各模块报「改写游戏程序（字节）」，总数 = 模块字节 × 轮数，多出的轮加总数、已完成不退；
  package.announce 进本步就把本步会出现的计数各报一行 0（改写游戏程序、打包游戏资源、写单一 IMG、步序计数「打安卓包」k/7）；
  三个名字与写端 / 里程碑标签逐字相同，整单进度（pack/jobs/overall.py）按本步各计数平均：拷完资源后本步 1/3，不会一下到顶再停住。
"""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'pack/jobs'))
sys.path.insert(0, str(ROOT / 'android/tools'))
import filecopy   # noqa: E402
import milestones   # noqa: E402
from overall import Overall, STEP_CAP   # noqa: E402

spec = importlib.util.spec_from_file_location('android_package_for_progress', ROOT / 'pack/targets/android/package.py')
package = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package)


def lines(path):
    return [line.rstrip('\n').split('\t')[1:] for line in Path(path).read_text(encoding='utf-8').splitlines()]


class PackProgressTest(unittest.TestCase):
    def test_make_pack_reports_copied_bytes(self):
        with tempfile.TemporaryDirectory() as tmp:
            out, progress = Path(tmp) / 'p', Path(tmp) / 'progress.tsv'
            subprocess.run([sys.executable, str(ROOT / 'android/tools/make_pack.py'), str(out), '--synthetic'],
                           check=True, capture_output=True, env={**os.environ, 'S2A_PROGRESS': str(progress)})
            index = sum(int(row.split('\t')[1]) for row in (out / 'index.tsv').read_text(encoding='utf-8').splitlines())
            rows = [r for r in lines(progress) if r[0] == package.COPY_STAGE]
            self.assertTrue(rows, '没有「打包游戏资源」计数行')
            self.assertEqual(rows[0][1], '0')
            self.assertEqual(rows[-1], [package.COPY_STAGE, str(2 * index), str(2 * index)])   # 合成包没有缓存：拷贝 + 算摘要
            self.assertGreaterEqual(index, 20)
            rw = [r for r in lines(progress) if r[0] == package.REWRITE_STAGE]
            self.assertTrue(rw, '没有「改写游戏程序（字节）」计数行')
            self.assertEqual(rw[0][1], '0')
            self.assertEqual(rw[-1][1], rw[-1][2])
            self.assertGreaterEqual(int(rw[-1][2]), 20)
            self.assertLess(lines(progress).index(rw[-1]), lines(progress).index(rows[0]))   # 改写报满在拷资源开始之前

    def test_announce_writes_zero_rows_first(self):
        with tempfile.TemporaryDirectory() as tmp:
            root, progress = Path(tmp) / 'root', Path(tmp) / 'progress.tsv'
            (root / 'romfs').mkdir(parents=True)
            (root / 'exefs').mkdir()
            (root / 'romfs' / 'a.bin').write_bytes(b'x' * 100)
            (root / 'exefs' / 'main').write_bytes(b'm' * 40)
            (root / 'b.bin').write_bytes(b'y' * 23)
            with unittest.mock.patch.dict(os.environ, {'S2A_PROGRESS': str(progress)}):
                steps = package.announce(root)
                steps.step()
            self.assertEqual(lines(progress), [[package.REWRITE_STAGE, '0', '40'],
                                               [package.COPY_STAGE, '0', '163'], [package.IMG_STAGE, '0', '163'],
                                               [package.STEP, '0', '7'], [package.STEP, '1', '7']])

    def test_names_match_writers_and_label(self):
        android = dict((m[0], m[1]) for m in milestones.MILESTONES)['android']
        self.assertEqual(package.STEP, android)
        self.assertIn(f"COPY_STAGE = '{package.COPY_STAGE}'", (ROOT / 'android/tools/make_pack.py').read_text(encoding='utf-8'))
        self.assertIn(f"REWRITE_STAGE = '{package.REWRITE_STAGE}'", (ROOT / 'android/tools/make_pack.py').read_text(encoding='utf-8'))
        self.assertIn(f"Ticker('{package.IMG_STAGE}'", (ROOT / 'pack/img.py').read_text(encoding='utf-8'))
        steps = (ROOT / 'pack/targets/android/package.py').read_text(encoding='utf-8').count('steps.step()')
        self.assertEqual(steps, package.PHASES)

    def test_plain_copy_reports_whole_size(self):
        with tempfile.TemporaryDirectory() as tmp:
            src, dst = Path(tmp) / 'a', Path(tmp) / 'b'
            data = os.urandom(3 << 20)
            src.write_bytes(data)
            got = []
            with unittest.mock.patch.object(filecopy, '_clonefile', None), unittest.mock.patch.object(filecopy, 'fcntl', None):
                self.assertFalse(filecopy.copy_file(str(src), str(dst), progress=got.append))
            self.assertEqual(got, [len(data)])
            self.assertEqual(dst.read_bytes(), data)
            self.assertEqual(os.stat(dst).st_mtime, os.stat(src).st_mtime)   # 同 copy2：带上时间戳

    def test_rewrite_extra_round_grows_total(self):
        spec2 = importlib.util.spec_from_file_location('make_pack_for_progress', ROOT / 'android/tools/make_pack.py')
        mp = importlib.util.module_from_spec(spec2)
        spec2.loader.exec_module(mp)
        with tempfile.TemporaryDirectory() as tmp:
            exefs, progress = Path(tmp) / 'exefs', Path(tmp) / 'progress.tsv'
            exefs.mkdir()
            (exefs / 'main').write_bytes(b'm' * 30)
            (exefs / 'sdk').write_bytes(b's' * 70)
            with unittest.mock.patch.dict(os.environ, {'S2A_PROGRESS': str(progress)}):
                rb = mp.RewriteBytes(str(exefs), 2)
                for _ in range(3):   # 社区补丁剔了重来：第 3 轮
                    rb.round()
                    rb.tk.step(30); rb.tk.step(70)
                rb.finish()
            rows = [r[1:] for r in lines(progress)]
            self.assertEqual(len(rows), 1 + 2 + 1 + 4 + 1)   # 不限频：开头 0 行、每个模块各一行、第 3 轮加总数一行、报满
            self.assertEqual(rows[0], ['0', '200'])
            self.assertIn(['200', '300'], rows)   # 第 3 轮开始：总数加一轮、已完成不退
            self.assertEqual(rows[-1], ['300', '300'])
            done = [int(d) for d, _ in rows]
            self.assertEqual(done, sorted(done))

    def test_overall_moves_inside_step(self):
        o = Overall()
        o.plan([{'id': 'unpack', 'label': '解包'}, {'id': 'android', 'label': package.STEP}])
        o.feed('progress', 0, 'android', updates=[(package.REWRITE_STAGE, 0, 100), (package.COPY_STAGE, 0, 500),
                                                  (package.IMG_STAGE, 0, 500), (package.STEP, 0, 7)])
        mid_rewrite = o.feed('progress', 1, 'android', updates=[(package.REWRITE_STAGE, 50, 100)])
        self.assertAlmostEqual(mid_rewrite, round((1 + 0.5 / 4) / 2, 4))   # 改写到一半，整体就在走
        after_copy = o.feed('progress', 2, 'android', updates=[(package.REWRITE_STAGE, 100, 100), (package.COPY_STAGE, 500, 500), (package.STEP, 1, 7)])
        self.assertAlmostEqual(after_copy, round((1 + (1 + 1 + 0 + 1 / 7) / 4) / 2, 4))
        self.assertLess(after_copy, (1 + STEP_CAP) / 2)


if __name__ == '__main__':
    unittest.main()
