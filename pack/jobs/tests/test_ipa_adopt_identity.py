#!/usr/bin/env python3
"""adoptProduct 的产物身份（pack/jobs/ipa.py adopt_identity）：只按收程序件要读的文件算（library.kit_files，同 save_container_kit），按块读。
   12-06：原先 rglob 产物根全部文件、整读进内存拼接，产物根带 16 GB romfs.std 时峰值 28 GB、卡 20 分钟以上。期望按规则手写：
   ① 同一份产物两次 → 同一身份  ② 程序件（顶层 main、programs/<n>/ 里的文件、ctl/control.nacp）改一个字节 → 身份变
   ③ 资源镜像 romfs.std / game.img、点文件、.log 改了或加了 → 身份不变（收程序件不读它们）  ④ 资源包号 / 壳号变 → 身份变
   ⑤ 身份的文件集合 = save_container_kit 存下的文件集合（同一份清单）"""
import tempfile
import unittest
from pathlib import Path

from jobcase import JobCase
import ipa
import library


class AdoptIdentity(JobCase):

    def product(self):
        r = Path(tempfile.mkdtemp(dir=self.root))
        (r / "main.npdm").write_bytes(b"npdm")
        (r / "main").write_bytes(b"main-code")
        (r / "ctl").mkdir(); (r / "ctl/control.nacp").write_bytes(b"nacp")
        (r / "programs/1").mkdir(parents=True); (r / "programs/1/main.npdm").write_bytes(b"npdm1"); (r / "programs/1/main").write_bytes(b"code1")
        (r / "romfs.std").write_bytes(b"R" * 4096)
        (r / "build.log").write_text("log")
        return r

    def test_identity_covers_kit_files_only(self):
        r = self.product()
        base = ipa.adopt_identity(r, "pack1", "shell1")
        self.assertEqual(ipa.adopt_identity(r, "pack1", "shell1"), base)   # ①
        for rel in ("main", "programs/1/main", "ctl/control.nacp"):   # ②
            with self.subTest(changed=rel):
                p = r / rel; old = p.read_bytes(); p.write_bytes(old + b"x")
                self.assertNotEqual(ipa.adopt_identity(r, "pack1", "shell1"), base)
                p.write_bytes(old)
        self.assertEqual(ipa.adopt_identity(r, "pack1", "shell1"), base)
        (r / "romfs.std").write_bytes(b"S" * 8192); (r / "game.img").write_bytes(b"img")   # ③
        (r / ".DS_Store").write_bytes(b"ds"); (r / "build.log").write_text("other log")
        self.assertEqual(ipa.adopt_identity(r, "pack1", "shell1"), base)
        self.assertNotEqual(ipa.adopt_identity(r, "pack2", "shell1"), base)   # ④
        self.assertNotEqual(ipa.adopt_identity(r, "pack1", "shell2"), base)

    def test_identity_files_equal_saved_kit(self):
        r = self.product()
        kit = library.save_container_kit(self.c, "0100000000010000", r)   # ⑤
        saved = sorted(p.relative_to(kit).as_posix() for p in kit.rglob("*") if p.is_file())
        self.assertEqual(sorted(rel for rel, _ in library.kit_files(r)), saved)
        self.assertEqual(saved, ["ctl/control.nacp", "main", "main.npdm", "programs/1/main", "programs/1/main.npdm"])


if __name__ == "__main__":
    unittest.main()
