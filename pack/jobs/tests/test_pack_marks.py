# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""刚出完包，立刻推手机 / 起局核记号，不判「逐款表变了」（出包时记的 tablesId 与更新时比的是同一份：都带程序号）。
真跑 ipa._swap_pack 写 iPhone 记录 → rr.pending_ios 读；真跑 build.rewrite_marks 写 Mac 清单 → rr.refresh_mac 读。
S 级优化按关的几例只看改写器指纹与逐款表；按开的几例（SgradeMarks）真跑 patches.prepare 记补丁记号：查库成功 → 两处都不判变；
  出包期间补丁库变了、查库没成、记号是别的款的 → 照旧判变。撤 ipa.py / build.py 写记号 → 各自那条红。
期望手写：有指纹规则（runtime/fix/match/<程序号>.tsv）的款、没有规则的款，两处都不判变；规则改了之后要判变（反过来证明记号不是恒相同）。
撤 ipa.py 传程序号 → iPhone 那条红；撤 build.py 传程序号 → Mac 那条红。"""
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock

import jobcase

import build
import host_update
import ipa
import layout
import rewrite_refresh as rr

GID, BID = "0100FE701475A000", "24e483af4f3bed10"


class PackMarks(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp()); self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)
        self.eng = self.root / "engine"
        for d in ("runtime/fix/match", "runtime/fps", "pack/orch"):
            (self.eng / d).mkdir(parents=True)
        shutil.copy(jobcase.ROOT / "pack/orch/dirrename.py", self.eng / "pack/orch/dirrename.py")
        self.c = jobcase.fake_context(self.root, private=self.root, emit=lambda *a, **k: None, library=self.root / "library", work_root=self.root / "work", engine=self.eng, env=lambda: {}, catalog=lambda: {"games": [{"id": GID}]})
        self.info = {}
        self.image, self.pack = self.root / "game/image/ios", self.root / "game/build/ios"
        self.image.mkdir(parents=True); self.pack.mkdir(parents=True)
        sys.path.append(str(jobcase.ROOT))
        for s in (mock.patch.object(layout, "image_ios", return_value=self.image), mock.patch.object(layout, "root_of", return_value=self.root / "game"), mock.patch.object(layout, "hide"),
                  mock.patch.object(layout, "update_info", side_effect=lambda c, g, **f: self.info.setdefault(g, {}).update(f)),
                  mock.patch.object(layout, "game_info", side_effect=lambda c, g: self.info.get(g, {})),
                  mock.patch.object(host_update, "engine_compat", return_value={}), mock.patch.object(host_update, "built_by", return_value="t"),
                  mock.patch.object(ipa, "current_shell_id", return_value="s"), mock.patch.object(rr, "game_bid", return_value=BID),
                  mock.patch.object(rr, "rewriter_id", return_value="rid"), mock.patch.object(rr, "sgrade_off", return_value=True)):
            s.start(); self.addCleanup(s.stop)

    def rules(self, body):
        f = self.eng / "runtime/fix/match" / (GID + ".tsv")
        f.write_text(body) if body else f.unlink(missing_ok=True)

    def test_iphone_fresh_pack_not_pending(self):
        for body in ("", "group g\n"):
            with self.subTest(rules=bool(body)):
                self.rules(body); self.info.clear(); shutil.rmtree(self.image); self.image.mkdir(); self.pack.mkdir(exist_ok=True)
                ipa._swap_pack(self.c, GID, self.pack, "w")
                self.assertEqual(rr.pending_ios(self.c, [GID], "rid"), [])
        self.rules("group g2\n")
        self.assertEqual(rr.pending_ios(self.c, [GID], "rid"), [GID], "规则改了要判变：记号不是恒相同")

    def test_mac_fresh_pack_not_redone(self):
        for body in ("", "group g\n"):
            with self.subTest(rules=bool(body)):
                self.rules(body)
                run = self.root / "mac"; shutil.rmtree(run, ignore_errors=True); (run / "exefs").mkdir(parents=True)
                (run / "exefs/main").write_bytes(bytes(0x40) + bytes.fromhex(BID) + bytes(8))
                (run / "manifest.json").write_text(json.dumps(dict(files={}, **build.rewrite_marks(self.c, GID, run))))
                with mock.patch.object(rr, "static_big", side_effect=AssertionError("刚出完包不该重改写")):   # 重改写一段的第一步：走到它就是判变了
                    self.assertFalse(rr.refresh_mac(self.c, GID, run))

    def test_old_empty_mark_is_redone_once_then_kept(self):
        self.rules("group g\n")
        self.info[GID] = {"ios": {"rewriterId": "rid", "tablesId": ""}}   # 升级前记的
        self.assertEqual(rr.pending_ios(self.c, [GID], "rid"), [GID], "旧记录升级后第一次判变")
        self.info[GID] = {"ios": {"rewriterId": "rid", "tablesId": rr.tables_id(self.c, BID, GID)}}   # check_and_update 写回的
        self.assertEqual(rr.pending_ios(self.c, [GID], "rid"), [], "写回之后不再判变")


class SgradeMarks(PackMarks):
    def setUp(self):
        super().setUp()
        import cheats, patches
        self.ver = "v1"
        self.ex = self.root / "x"; (self.ex / "exefs").mkdir(parents=True)
        for s in (mock.patch.object(rr, "sgrade_off", return_value=False), mock.patch.object(rr, "sgrade_key", side_effect=lambda c, g, rid, bid: f"{rid}:{g}:{self.ver}:{bid.upper()}"),
                  mock.patch.object(patches, "module_bids", return_value={"main": BID}), mock.patch.object(patches, "fetch", side_effect=lambda *a, **k: []),
                  mock.patch.object(cheats, "fetch"), mock.patch.object(cheats, "cheats_dir", return_value=self.root / "none"), mock.patch.object(layout, "entries", return_value=[])):
            s.start(); self.addCleanup(s.stop)
        self.prep = lambda gid=GID, target="ios": patches.prepare(self.c, dict(id=gid), self.ex, {}, target=target)
        self.patches = patches

    test_iphone_fresh_pack_not_pending = test_mac_fresh_pack_not_redone = test_old_empty_mark_is_redone_once_then_kept = None

    def swap(self):
        self.info.pop(GID, None); self.pack.mkdir(exist_ok=True); shutil.rmtree(self.image); self.image.mkdir()
        ipa._swap_pack(self.c, GID, self.pack, "w")
        return rr.pending_ios(self.c, [GID], "rid")

    def test_iphone(self):
        self.prep(); self.assertEqual(self.swap(), [])
        self.prep(); self.ver = "v2"; self.assertEqual(self.swap(), [GID], "出包期间补丁库变了：照旧要补")
        self.prep("0100000000000001"); self.assertEqual(self.swap(), [GID], "别的款的记号不算")

    def test_iphone_lookup_failed_not_marked(self):
        self.prep()
        with mock.patch.object(self.patches, "fetch", side_effect=OSError("x")):
            self.prep()
        self.assertEqual(self.swap(), [GID], "查库没成、这次没带补丁：以后要补")

    def test_iphone_player_turned_off_not_marked(self):
        self.prep(); self.c.r = {"sgrade": False}; self.prep(); self.c.r = {}
        self.assertEqual(self.patches.packed(self.c, GID), {}, "玩家取消了：不记，以后在游戏库里打开要能补")

    def test_mac(self):
        run = self.root / "mac"; (run / "exefs").mkdir(parents=True)
        (run / "exefs/main").write_bytes(bytes(0x40) + bytes.fromhex(BID) + bytes(8))
        self.prep(target="mac")
        (run / "manifest.json").write_text(json.dumps(dict(files={}, **build.rewrite_marks(self.c, GID, run))))
        with mock.patch.object(rr, "sgrade_rewrite", side_effect=AssertionError("刚出完包不该重改写")):
            self.assertFalse(rr.refresh_mac(self.c, GID, run))


if __name__ == "__main__":
    unittest.main()
