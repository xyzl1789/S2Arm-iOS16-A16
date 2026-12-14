"""社区补丁与金手指查库（pack/jobs/patches.py，11-13 起读我们下载站的统一包）：按程序号 / 主程序构建号要包、核包与条目 sha256、
生成 pack/cpatch.py 认的 INDEX.tsv，金手指交 cheats。不联网：下载站换成本地目录（S2A_PATCH_BASE）。期望按规则手写"""
import base64, contextlib, gzip, hashlib, io, json, os, shutil, sys, tempfile, unittest
from unittest.mock import patch
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import patches

GID = "01006F8002326000"
MAIN = "FF1D1C05670DB6021C85B624A710B963" + "0" * 32
SDK = "A226048605D3597F90CB1067D141CD36647B90CD"


class Ctx:
    def __init__(self, root):   # 游戏库：玩家导入的 mod 在 <库>/<款>/mods（fetch 带上 mod 代码补丁）
        self.private = root / "priv"; self.library = root / "lib"; self.work_root = root / "work"
        self.tool_root = lambda gid=None: self.work_root   # 这款所在库的工具缓存（core.Context.tool_root）
        self.library.mkdir(parents=True, exist_ok=True)   # 库根要在（core.make_dirs 不替作业把不在的库根建出来）


def nso(path, bid_hex):
    path.parent.mkdir(parents=True, exist_ok=True)
    b = bytearray(0x100); b[0:4] = b"NSO0"; b[0x40:0x60] = bytes.fromhex(bid_hex); path.write_bytes(bytes(b))


def it(data, kind, cat, name, gids, bids, repo="o/r", path="x", member="", **kw):
    return dict(id=hashlib.sha256(data).hexdigest()[:16], kind=kind, cat=cat, name=name, gids=gids, bids=bids, target_fps=kw.get("fps", ""), aspect=kw.get("aspect", ""),
                source=dict(repo=repo, commit="a" * 40, path=path, member=member), license=kw.get("lic", ""), author=kw.get("author", ""),
                sha256=kw.get("sha", hashlib.sha256(data).hexdigest()), data=base64.b64encode(data).decode(), **({"dir": kw["dir"]} if kw.get("dir") else {}))


class PatchesTests(unittest.TestCase):
    def setUp(self):
        self.t = Path(tempfile.mkdtemp()); self.c = Ctx(self.t)
        self.exefs = self.t / "exefs"; nso(self.exefs / "main", MAIN); nso(self.exefs / "sdk", SDK + "0" * 24); (self.exefs / "main.npdm").write_bytes(b"x")
        self.fps, self.ws, self.ch = b"@nsobid-FF1D1C05670DB6021C85B624A710B963\n@enabled\n", b"ws", b"[Inf HP]\n04000000 00000010 00000001\n"
        self.base = self.t / "site"
        self.bundles = {
            f"g/{GID}": [it(self.ws, "pchtxt", "widescreen", "1.0.pchtxt", [GID], [], path=f"G [{GID}].zip", member="[21x9]/exefs/1.0.pchtxt", aspect="21:9"),   # 按程序号
                         it(self.ch, "cheat", "cheat", "FF1D1C05670DB602.txt", [GID], ["FF1D1C05670DB602"], repo="bad1dea/NXCheats", author="a", lic="MIT"),
                         it(b"other", "pchtxt", "gfx", "bad.pchtxt", [GID], [], sha="0" * 64)],                                                      # 内容与条目不符：不收
            "b/FF1D1C05670DB602": [it(self.fps, "pchtxt", "fps", "fps.pchtxt", [], ["FF1D1C05670DB6021C85B624A710B963"], path="a/fps.pchtxt", fps="60", lic="MIT")],   # 按主程序构建号
            f"b/{SDK[:16]}": [it(b"sdk60", "pchtxt", "fps", "sdk60.pchtxt", [], [SDK])],   # sdk 构建号各游戏相同：不按它要包
        }
        self.pso = None   # 这款的管线种子原文（g/<程序号>.pso.tsv.gz；None = 下载站没有）
        self.publish()
        self._base_was = os.environ.get("S2A_PATCH_BASE")   # 收尾放回原值（jobcase 给的「不连网」缺省），不 pop——同进程后面的出包用例别又去连网
        os.environ["S2A_PATCH_BASE"] = str(self.base)

    def publish(self, bad=None):
        man = {}
        for k, items in self.bundles.items():
            blob = gzip.compress(json.dumps(dict(schema=2, key=k, items=items)).encode())
            (self.base / k).parent.mkdir(parents=True, exist_ok=True); (self.base / (k + ".json.gz")).write_bytes(blob)
            man[k] = dict(sha256="f" * 64 if k == bad else hashlib.sha256(blob).hexdigest(), size=len(blob), items=len(items))
        pf = self.base / "g" / f"{GID}.pso.tsv.gz"
        if self.pso is not None:
            blob = gzip.compress(self.pso); pf.parent.mkdir(parents=True, exist_ok=True); pf.write_bytes(blob)
            man[f"g/{GID}.pso"] = dict(sha256=hashlib.sha256(blob).hexdigest(), size=len(blob), file=f"g/{GID}.pso.tsv.gz")
        elif pf.exists(): pf.unlink()
        (self.base / "index.json").write_text(json.dumps(dict(schema=2, generated=1, upstreams={}, bundles=man)))

    def tearDown(self):
        if self._base_was is None: os.environ.pop("S2A_PATCH_BASE", None)
        else: os.environ["S2A_PATCH_BASE"] = self._base_was
        shutil.rmtree(self.t, ignore_errors=True)

    def test_index_dirs_without_job_context(self):
        # 期望手写：维护方出包机道（pack/orch/oneclick_win.py --patches）只给缓存根、不带作业层（没有游戏库 / 资源目录），收到的类与作业层 fetch 相同（fps / gfx / widescreen；
        #   gfx 那条内容与条目不符不收，类目录仍按收下的条目建）；fps 索引里就是按主程序构建号要来的那份
        import types
        bare = types.SimpleNamespace(private=str(self.t / "lane"), r={})
        dirs = patches.index_dirs(bare, dict(id=GID), str(self.exefs))
        self.assertEqual(sorted(Path(d).name for d in dirs), sorted(Path(d).name for d in patches.fetch(self.c, dict(id=GID), str(self.exefs))))
        fps = next(Path(d) for d in dirs if Path(d).name == "fps")
        self.assertIn(hashlib.sha256(self.fps).hexdigest(), (fps / "INDEX.tsv").read_text(encoding="utf-8"))
        self.assertTrue(str(fps).startswith(str(self.t / "lane")))

    def test_quality_table_leaves_out_rejected_patch(self):
        # 期望手写（12-05 维护者：真机画面不对的补丁在质量表 pack/patch_quality.tsv 标「不纳入」，出包整份不进索引，各平台一起生效）：
        #   不放表时 Mac / 安卓都收 widescreen；表里按内容 sha256 前 16 位标了这份宽屏补丁后，两边都不再有 widescreen 目录，fps 照收；
        #   结论不是「不纳入」的行不剔
        self.assertIn("widescreen", [Path(d).name for d in patches.fetch(self.c, dict(id=GID), str(self.exefs))])
        table = self.t / "quality.tsv"
        sha16 = hashlib.sha256(self.ws).hexdigest()[:16]
        table.write_text("# 注释\nsha16\ttitle_id\tverdict\treason\n" + f"{sha16}\t{GID}\t不纳入\t真机画面不全\n", encoding="utf-8")
        with patch.object(patches, "QUALITY", table):
            for target in ("mac", "android"):
                names = [Path(d).name for d in patches.fetch(self.c, dict(id=GID), str(self.exefs), target)]
                self.assertNotIn("widescreen", names, target)
                self.assertIn("fps", names, target)
        table.write_text(f"sha16\ttitle_id\tverdict\treason\n{sha16}\t{GID}\t待查\t-\n", encoding="utf-8")
        with patch.object(patches, "QUALITY", table):
            self.assertIn("widescreen", [Path(d).name for d in patches.fetch(self.c, dict(id=GID), str(self.exefs), "android")])

    def test_ios_package_leaves_out_graphics_patches(self):
        # 期望手写：同一份统一包，Mac 收 fps / widescreen / gfx 三类，iPhone（target="ios"）不收没写方向的 gfx（11-13「画面补丁 iOS 不进包」，旧包条目都没有 dir）
        self.bundles[f"g/{GID}"].append(it(b"lod", "pchtxt", "gfx", "lod.pchtxt", [GID], []))
        self.publish()
        self.assertEqual([Path(d).name for d in patches.fetch(self.c, dict(id=GID), str(self.exefs))], ["fps", "gfx", "widescreen"])
        self.assertEqual([Path(d).name for d in patches.fetch(self.c, dict(id=GID), str(self.exefs), "ios")], ["fps", "widescreen"])

    def test_ios_package_takes_only_load_reducing_graphics(self):
        # 期望手写（11-16 维护者：iOS 收降负载画面补丁）：三份画面补丁 dir = load / quality / 不写；Mac 三份都收，iPhone 只收 load 那一份；
        #   INDEX.tsv 带 dir 列（pack/cpatch.py 读进第 14 列方向）
        self.bundles[f"g/{GID}"] += [it(b"nodof", "pchtxt", "gfx", "nodof.pchtxt", [GID], [], dir="load"),
                                     it(b"4k", "pchtxt", "gfx", "4k.pchtxt", [GID], [], dir="quality"),
                                     it(b"lod", "pchtxt", "gfx", "lod.pchtxt", [GID], [])]
        self.publish()
        def gfx_rows(target):
            d = next(Path(x) for x in patches.fetch(self.c, dict(id=GID), str(self.exefs), target) if Path(x).name == "gfx")
            rows = (d / "INDEX.tsv").read_text().splitlines()
            col = rows[0].split("\t").index("dir")
            return sorted((r.split("\t")[2].split("/")[-1], r.split("\t")[col]) for r in rows[1:])
        self.assertEqual(gfx_rows("mac"), [("4k.pchtxt", "quality"), ("lod.pchtxt", ""), ("nodof.pchtxt", "load")])
        self.assertEqual(gfx_rows("ios"), [("nodof.pchtxt", "load")])
        self.assertEqual(gfx_rows("android"), [("nodof.pchtxt", "load")])   # 安卓包同 iPhone 口径（手机包同一过滤）

    def test_maintainer_lane_filters_android_like_ios(self):
        # 期望手写：维护方出包机道（pack/orch/community_env.py --patches）给安卓包取补丁也按手机口径——没写方向的 gfx 不收，同 iPhone；Mac 道照收
        self.bundles[f"g/{GID}"].append(it(b"lod", "pchtxt", "gfx", "lod.pchtxt", [GID], []))
        self.publish()
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "orch"))
        import community_env
        ex = self.exefs.parent
        def kinds(target):
            out, _ = community_env.fetch(str(ex), GID, target, str(self.t / ("lane-" + target)), env={})
            return sorted(Path(d).name for d in out.get("S2A_CPATCH_DIRS", "").split(os.pathsep) if d)
        self.assertEqual(kinds("android"), ["fps", "widescreen"])
        self.assertEqual(kinds("ios"), ["fps", "widescreen"])
        self.assertEqual(kinds("mac"), ["fps", "gfx", "widescreen"])

    def test_fetch_by_gid_and_main_build_and_index(self):
        dirs = patches.fetch(self.c, dict(id=GID), str(self.exefs))
        self.assertEqual([Path(d).name for d in dirs], ["fps", "widescreen"])                     # 金手指不进画面补丁；内容不符的不收（gfx 没东西）；sdk 包不要
        fps = (Path(dirs[0]) / "INDEX.tsv").read_text().splitlines()
        self.assertEqual(fps[0].split("\t")[-2:], ["target_fps", "origin"])                         # cpatch.scan 按表头认帧率类；origin = 上游原路径
        row = dict(zip(fps[0].split("\t"), fps[1].split("\t")))
        self.assertEqual((row["title_id"], row["type"], row["license"], row["target_fps"], row["origin"]), (GID, "pchtxt", "MIT", "60", "o/r/a/fps.pchtxt"))
        self.assertEqual((Path(dirs[0]) / row["path"]).read_bytes(), self.fps)                      # 文件在索引目录之内、字节同上游
        ws = (Path(dirs[1]) / "INDEX.tsv").read_text().splitlines()
        row = dict(zip(ws[0].split("\t"), ws[1].split("\t")))
        self.assertEqual((Path(row["path"]).name, row["aspect"], row["origin"]), ("1.0.pchtxt", "21:9", f"o/r/G [{GID}].zip/[21x9]/exefs/1.0.pchtxt"))

    def test_pso_seeds_go_to_seed_stage_not_rewriter(self):
        # 期望手写：管线种子（下载站 g/<程序号>.pso.tsv.gz）不进 S2A_CPATCH_DIRS（目录仍只有 fps / widescreen），解开的原文原样落到 games/<程序号>/pso/cloud.tsv，
        #   prepare 交 S2A_PSO_SOURCES_EXTRA；统一包里旧式 kind = pso 条目不用（只认一种）；云端撤掉种子后再出包 → 旧文件清掉、不再交
        seed = b"R\t" + b"00" * 432 + b"\n"
        self.bundles[f"g/{GID}"].append(it(b"R\told\n", "pso", "pso", "a.tsv", [GID], [], repo="S2Arm/pso-seeds"))
        self.pso = seed
        self.publish()
        import cheats
        real = cheats.main_build; cheats.main_build = lambda c, g: "FF1D1C05670DB602"; self.addCleanup(setattr, cheats, "main_build", real)
        self.c.library = self.t / "lib"; self.c.engine = self.t / "engine"
        env = {}
        patches.prepare(self.c, dict(id=GID), self.t, env)
        self.assertEqual([Path(d).name for d in env["S2A_CPATCH_DIRS"].split(os.pathsep)], ["fps", "widescreen"])
        d = Path(env["S2A_PSO_SOURCES_EXTRA"])
        self.assertEqual([(f.name, f.read_bytes()) for f in d.iterdir()], [("cloud.tsv", seed)])
        # 出包页取消「S 级优化（Beta）」（请求 sgrade = false）：不带社区补丁与金手指、改写阶段整体不编（S2A_CPATCH=none），管线种子照带
        self.c.r = {"sgrade": False}
        env = {"S2A_CPATCH_DIRS": "x", "S2A_CHEATS_DIRS": "y"}
        patches.prepare(self.c, dict(id=GID), self.t, env)
        self.assertEqual(env, {"S2A_CPATCH": "none", "S2A_PSO_SOURCES_EXTRA": str(d)})
        self.c.r = {}
        self.pso = None; self.publish()
        env = {}
        patches.prepare(self.c, dict(id=GID), self.t, env)
        self.assertNotIn("S2A_PSO_SOURCES_EXTRA", env)
        self.assertFalse(d.exists())

    def test_pso_sources_include_iphone_seen_first(self):
        # 期望手写（11-20）：这款 games/<程序号>/seen/ 里有 iPhone 拉回的见过表（.tsv）→ S2A_PSO_SOURCES_EXTRA = seen 目录、云端种子目录，按这个先后；
        #   seen 只有别的文件 / 没有 seen → 同原来只交云端目录；云端也没有、只有 seen → 只交 seen
        import layout
        seed = b"R\t" + b"00" * 432 + b"\n"
        self.pso = seed
        self.publish()
        import cheats
        real = cheats.main_build; cheats.main_build = lambda c, g: "FF1D1C05670DB602"; self.addCleanup(setattr, cheats, "main_build", real)
        self.c.library = self.t / "lib"; self.c.engine = self.t / "engine"
        seen = layout.path(self.c, GID, "seen"); seen.mkdir(parents=True, exist_ok=True); (seen / "notes.txt").write_text("x")
        env = {}; patches.prepare(self.c, dict(id=GID), self.t, env)
        cloud = env["S2A_PSO_SOURCES_EXTRA"]
        self.assertNotIn(os.pathsep, cloud)                                   # seen 里没有 .tsv：只交云端
        (seen / "phone1.tsv").write_text("S\t1111222233334444_b\t0\n")
        env = {}; patches.prepare(self.c, dict(id=GID), self.t, env)
        self.assertEqual(env["S2A_PSO_SOURCES_EXTRA"].split(os.pathsep), [str(seen), cloud])
        self.pso = None; self.publish()
        env = {}; patches.prepare(self.c, dict(id=GID), self.t, env)
        self.assertEqual(env["S2A_PSO_SOURCES_EXTRA"], str(seen))             # 云端撤了种子、本机见过表还在：只交 seen

    def test_cheat_rows(self):
        self.assertEqual(patches.cheat_rows(self.c, GID, {"FF1D1C05670DB602"}),
                         [("FF1D1C05670DB602", self.ch.decode(), "bad1dea/NXCheats", "a", "MIT", "x")])
        self.assertEqual(patches.cheat_rows(self.c, GID, {"0000000000000000"}), [])                 # 别的版本不取

    def test_bundle_hash_mismatch_is_rejected(self):
        self.publish(bad=f"g/{GID}")
        dirs = patches.fetch(self.c, dict(id=GID), str(self.exefs))
        self.assertEqual([Path(d).name for d in dirs], ["fps"])                                      # 程序号那个包对不上清单：整包不收

    def test_offline_uses_cache_then_skips(self):
        self.assertTrue(patches.fetch(self.c, dict(id=GID), str(self.exefs)))
        shutil.rmtree(self.base)
        self.assertEqual(len(patches.fetch(self.c, dict(id=GID), str(self.exefs))), 2)              # 下载站不可达：清单与包都用缓存
        shutil.rmtree(self.c.private)
        self.assertEqual(patches.fetch(self.c, dict(id=GID), str(self.exefs)), [])                   # 没缓存：跳过，不挡出包

    def snapshot(self, bundles):
        """随启动器安装的快照（tools/patch_pack.py snapshot 同格式）：index.json + 各包"""
        import io, tarfile
        p = self.t / "res" / "CommunityPatches" / "patches-v2.tar"; p.parent.mkdir(parents=True, exist_ok=True)
        man, blobs = {}, {}
        for k, items in bundles.items():
            blob = gzip.compress(json.dumps(dict(schema=2, key=k, items=items)).encode()); blobs[k] = blob
            man[k] = dict(sha256=hashlib.sha256(blob).hexdigest(), size=len(blob), items=len(items))
        with tarfile.open(p, "w") as t:
            for n, data in [("index.json", json.dumps(dict(schema=2, generated=1, upstreams={}, bundles=man)).encode())] + [(k + ".json.gz", b) for k, b in blobs.items()]:
                ti = tarfile.TarInfo(n); ti.size = len(data); t.addfile(ti, io.BytesIO(data))
        self.c.r = {"resources": str(self.t / "res")}
        return blobs

    def snapshot_v3(self, bundles):
        """同一份快照转成随包的 v3（tools/patch_pack.py to_v3：原文分块 xz），v2 删掉"""
        self.snapshot(bundles)
        sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools")); import patch_pack
        d = self.t / "res" / "CommunityPatches"
        patch_pack.to_v3(str(d / "patches-v2.tar"), str(d / "patches-v3.tar")); (d / "patches-v2.tar").unlink()
        return d / "patches-v3.tar"

    def test_v3_snapshot_offline_and_corruption(self):
        # 随包 v3（11-16）：云端不通、没增量缓存 → 用 v3 快照，条目同 v2；改坏一块的一个字节 → 那个包核不过、不用（不打错补丁）
        old_g = [dict(self.bundles[f"g/{GID}"][0], name="old.pchtxt")]
        p = self.snapshot_v3({"b/FF1D1C05670DB602": self.bundles["b/FF1D1C05670DB602"], f"g/{GID}": old_g})
        self.assertEqual(patches._snapshot_path(self.c).name, "patches-v3.tar")
        shutil.rmtree(self.base)
        dirs = patches.fetch(self.c, dict(id=GID), str(self.exefs))
        self.assertEqual(sorted(Path(d).name for d in dirs), ["fps", "widescreen"])
        ws = (Path(dirs[1]) / "INDEX.tsv").read_text().splitlines()
        self.assertEqual(Path(dict(zip(ws[0].split("\t"), ws[1].split("\t")))["path"]).name, "old.pchtxt")
        import io, lzma, tarfile
        with tarfile.open(p) as t:
            members = [(m, t.extractfile(m).read()) for m in t.getmembers()]
            index = json.loads(t.extractfile("index.json").read())
        with tarfile.open(p, "w") as t:
            for m, data in members:
                if m.name.startswith("blk/"):   # 每个包在本块里的那一段各改一个字节（按清单的 off / len）
                    raw = bytearray(lzma.decompress(data))
                    for v in index["bundles"].values():
                        if f"blk/{v['block']:04d}.xz" == m.name: raw[v["off"] + v["len"] // 2] ^= 0x20
                    data = lzma.compress(bytes(raw))
                ti = tarfile.TarInfo(m.name); ti.size = len(data); t.addfile(ti, io.BytesIO(data))
        shutil.rmtree(self.c.private, ignore_errors=True)
        self.assertEqual(patches.fetch(self.c, dict(id=GID), str(self.exefs)), [])

    def test_local_snapshot_first_cloud_increments(self):
        # 本地优先、云端兜底（11-13）：快照与云端同 sha 的包不下载；云端更新了的这一个增量下；云端不通只用快照
        same = {k: self.bundles[k] for k in ("b/FF1D1C05670DB602",)}
        old_g = [dict(self.bundles[f"g/{GID}"][0], name="old.pchtxt")]   # 快照里这款的包是旧的
        self.snapshot(dict(same, **{f"g/{GID}": old_g}))
        real, calls = patches._get, []
        patches._get = lambda url: (calls.append(url), real(url))[1]
        try:
            dirs = patches.fetch(self.c, dict(id=GID), str(self.exefs))
            self.assertEqual([Path(d).name for d in dirs], ["fps", "widescreen"])
            got = sorted(Path(u).name for u in calls)
            self.assertEqual(got, [f"{GID}.json.gz", "index.json"])                                  # 只下了云端更新了的那一个包（外加清单）
            self.assertEqual(Path(dict(zip(*[l.split("\t") for l in (Path(dirs[1]) / "INDEX.tsv").read_text().splitlines()[:2]]))["path"]).name, "1.0.pchtxt")   # 用的是云端新的
            shutil.rmtree(self.base); shutil.rmtree(self.c.private / "community-cache")
            calls.clear()
            dirs = patches.fetch(self.c, dict(id=GID), str(self.exefs))                                 # 云端不通、没有增量缓存：只用快照
            self.assertEqual(sorted(Path(d).name for d in dirs), ["fps", "widescreen"])
            ws = (Path(dirs[1]) / "INDEX.tsv").read_text().splitlines()
            self.assertEqual(Path(dict(zip(ws[0].split("\t"), ws[1].split("\t")))["path"]).name, "old.pchtxt")
        finally:
            patches._get = real

    def test_cloud_manifest_fetched_once_per_job(self):
        # 12-05 Windows 出包机：一次出包的 prepare 里云端清单取了 4 次（金手指、统一包、补丁记号 _has_fpsl、version_key），每次 4–10 秒。
        #   期望手写：同一下载站，sources 两次 + version_key 一次 → index.json 只取 1 次；换一个下载站地址另取 1 次
        real, calls = patches._get, []
        patches._get = lambda url: (calls.append(url), real(url))[1]
        try:
            patches.sources(self.c); patches.sources(self.c); patches.version_key(self.c, GID, MAIN)
            self.assertEqual([Path(u).name for u in calls], ["index.json"])
            other = self.t / "site2"; shutil.copytree(self.base, other)
            with patch.dict(os.environ, {"S2A_PATCH_BASE": str(other)}):
                patches.sources(self.c)
            self.assertEqual([Path(u).name for u in calls], ["index.json", "index.json"])
        finally:
            patches._get = real

    def test_get_asks_for_gzip_and_unpacks_it(self):
        # 清单 824 KB 原样传 5.7 秒、压缩传 2.2 秒（12-05 Windows 出包机所在网络）：请求带 Accept-Encoding: gzip，回的是压缩的就解开。期望手写
        body = json.dumps(dict(schema=2, bundles={})).encode()
        class Resp:
            def __init__(self, data, enc): self.data, self.headers = data, {"Content-Encoding": enc} if enc else {}
            def read(self, n): return self.data[:n]
            def __enter__(self): return self
            def __exit__(self, *a): return False
        seen = []
        for data, enc in ((gzip.compress(body), "gzip"), (body, None)):
            with patch.object(patches.urllib.request, "urlopen", lambda req, timeout: (seen.append(req.get_header("Accept-encoding")), Resp(data, enc))[1]):
                self.assertEqual(patches._get("https://example.invalid/index.json"), body)
        self.assertEqual(seen, ["gzip", "gzip"])

    # ---- 解包同时提前下载（patches.Prefetch，12-05：Windows 出包机约 150 KB/s，解包读满后下载要停 15 秒）。期望按下载站上的文件手算 ----
    def prefetch_ctx(self, private, cancelled=False):
        import cheats
        real = cheats.main_build; cheats.main_build = lambda c, g: "FF1D1C05670DB602"; self.addCleanup(setattr, cheats, "main_build", real)
        c = Ctx(self.t / private); c.library = self.t / "lib"; c.engine = Path(__file__).resolve().parents[3]; c.r = {}; c.cancelled = cancelled
        return c

    def counting(self):
        real, calls = patches._get, []
        def get(url, tick=None):
            calls.append(Path(url).name)
            return real(url) if tick is None else real(url, tick)
        patches._get = get; self.addCleanup(setattr, patches, "_get", real)
        return calls

    def test_prefetch_then_prepare_downloads_nothing_more_and_same_result(self):
        # 期望手写：提前下载取清单 1 次、下 g/<程序号>、管线种子、b/<主程序构建号> 各 1 次；之后 prepare 一次网也不连，
        #   交改写阶段的环境与各类 INDEX.tsv 与不提前下载时逐字相同（只差私有目录前缀）
        self.pso = b"R\t" + b"00" * 432 + b"\n"; self.publish()
        plain = self.prefetch_ctx("plain"); env_plain = {}
        patches.prepare(plain, dict(id=GID), self.t, env_plain)
        calls = self.counting()
        c = self.prefetch_ctx("pre"); prog = self.t / "progress.tsv"
        pre = patches.start_prefetch(c, dict(id=GID), self.t, {"S2A_PROGRESS": str(prog)})
        pre.thread.join(10)
        self.assertEqual((calls[0], sorted(calls[1:])), ("index.json", sorted([f"{GID}.json.gz", f"{GID}.pso.tsv.gz", "FF1D1C05670DB602.json.gz"])))
        calls.clear(); env = {}
        patches.prepare(c, dict(id=GID), self.t, env)
        self.assertEqual(calls, [], "提前下载过：prepare 不再连网")
        norm = lambda e, root: {k: v.replace(str(root), "<P>") for k, v in e.items()}
        self.assertEqual(norm(env, self.t / "pre"), norm(env_plain, self.t / "plain"))
        for cat in ("fps", "widescreen"):
            rel = Path("priv/community-cache/games") / GID / cat / "INDEX.tsv"
            self.assertEqual((self.t / "pre" / rel).read_text(), (self.t / "plain" / rel).read_text())
        self.assertIsNone(getattr(c, "patch_prefetch", None))

    def test_prefetch_downloads_bundles_at_the_same_time(self):
        # 三个包同时下（下载站单条连接限速，串行 13.6–16.6 秒、同时 5.1–5.5 秒）：假下载要等三个都开始了才放行（串行时第一个等 5 秒超时、没取到）
        import threading
        self.pso = b"R\t" + b"00" * 432 + b"\n"; self.publish()
        # 栅栏上限 60 秒只防挂死（12-07：原 5 秒，门禁机停顿时假红）；串行下载时第一个等满 60 秒、栅栏破，三个包都取不到 → 红
        real, gate = patches._get, threading.Barrier(3, timeout=60)
        def get(url, tick=None):
            if not url.endswith("index.json"):
                gate.wait()
            return real(url) if tick is None else real(url, tick)
        patches._get = get; self.addCleanup(setattr, patches, "_get", real)
        c = self.prefetch_ctx("pre")
        patches.start_prefetch(c, dict(id=GID), self.t, {}).thread.join(120)
        got = sorted(p.name for p in (self.t / "pre/priv/community-cache/v2").rglob("*.gz"))
        self.assertEqual(got, sorted([f"{GID}.json.gz", f"{GID}.pso.tsv.gz", "FF1D1C05670DB602.json.gz"]))

    def prefetch_rows(self, private, get=None):
        """跑一次提前下载 → 进度文件里「下载社区补丁（字节）」各行 [已收, 总数]（整数）"""
        if get:
            real = patches._get; patches._get = get; self.addCleanup(setattr, patches, "_get", real)
        c = self.prefetch_ctx(private); prog = self.t / (private + ".tsv"); prog.unlink(missing_ok=True)
        patches.start_prefetch(c, dict(id=GID), self.t, {"S2A_PROGRESS": str(prog)}).thread.join(10)
        lines = [l.split("\t") for l in prog.read_text(encoding="utf-8").splitlines()]
        self.assertTrue(all(l[1] == "下载社区补丁（字节）" for l in lines))
        return [[int(l[2]), int(l[3])] for l in lines], c

    def test_prefetch_reports_bytes(self):
        # 进度协议「下载社区补丁（字节） 已收 / 总数」。期望按下载站上的文件手算：清单 index.json m 字节、要下的三个包 n 字节。
        #   ① 起跑就报 0/估值（第一次出包没有记录 → 兜底常量 317624）；② 有 Content-Length（这里本地文件即全长）→ 换成 0/m（替换、不累加）；
        #   ③ 清单收完 → m/(m+n)；④ 收满 (m+n)/(m+n)。实收 m 写回私有缓存，第二次出包起跑就报 0/m
        self.pso = b"R\t" + b"00" * 432 + b"\n"; self.publish()
        m = (self.base / "index.json").stat().st_size
        n = sum((self.base / f).stat().st_size for f in (f"g/{GID}.json.gz", f"g/{GID}.pso.tsv.gz", "b/FF1D1C05670DB602.json.gz"))
        rows, c = self.prefetch_rows("pre")
        self.assertEqual(rows, [[0, 317624], [0, m], [m, m + n], [m + n, m + n]])
        self.assertEqual((Path(c.private) / "community-cache" / "manifest-bytes.txt").read_text().strip(), str(m))
        shutil.rmtree(Path(c.private) / "community-cache" / "v2")   # 包要重下，清单估值留着
        rows2, _ = self.prefetch_rows("pre")
        self.assertEqual(rows2[0], [0, m], "第二次出包：起跑按上一次实收报")

    def test_prefetch_bytes_without_content_length(self):
        # 清单按压缩传、没有总长度（Content-Length）：估值不换，收完按实收抬。期望手写：估值比实收大 → 0/317624 起、清单收完 m/(m+n)；
        #   估值比实收小（缓存记的 100 < m）→ 0/100 起，收的过程中不报满也不倒退（不出现 已收 ≥ 总数 的中间行），收完 m/(m+n)；已收全程只增不减
        self.pso = b"R\t" + b"00" * 432 + b"\n"; self.publish()
        m = (self.base / "index.json").stat().st_size
        n = sum((self.base / f).stat().st_size for f in (f"g/{GID}.json.gz", f"g/{GID}.pso.tsv.gz", "b/FF1D1C05670DB602.json.gz"))
        real = patches._get
        def no_length(url, tick=None):
            data = real(url)
            if tick:
                tick(len(data))   # 只报收到的字节，不报总长度
            return data
        for private, guess, first in (("big", None, 317624), ("small", 100, 100)):
            if guess:
                p = self.t / private / "priv" / "community-cache" / "manifest-bytes.txt"; p.parent.mkdir(parents=True); p.write_text(f"{guess}\n")
            rows, _ = self.prefetch_rows(private, no_length)
            self.assertEqual((rows[0], rows[-1]), ([0, first], [m + n, m + n]), private)
            self.assertIn([m, m + n], rows, private)
            self.assertEqual([d for d, _ in rows], sorted(d for d, _ in rows), private + "：已收只增不减")
            self.assertFalse(any(d >= t for d, t in rows[:-1]), private + "：最后一行之前不报满")
            self.assertTrue({t for _, t in rows} <= {first, m + n}, private + "：总数只在收完清单时变一次")

    def test_prefetch_bytes_finish_when_nothing_downloaded(self):
        # 下载站不通：清单取不到、也没包要下 → 起跑报的 0/317624 收尾时按这个总数报满（计数不悬在 0，整体进度不被它拖住）；估值缓存不写
        shutil.rmtree(self.base)
        rows, c = self.prefetch_rows("off")
        self.assertEqual(rows, [[0, 317624], [317624, 317624]])
        self.assertFalse((Path(c.private) / "community-cache" / "manifest-bytes.txt").exists())

    def test_prefetch_waits_for_main_build_then_stops_on_request(self):
        # exefs/main 还没解出来：先取清单，等 main 出现（读出构建号）再一起下三个包；叫停后一个包都不下
        import time
        self.pso = b"R\t" + b"00" * 432 + b"\n"; self.publish()
        x = self.t / "fresh"; calls = self.counting()
        pre = patches.start_prefetch(self.prefetch_ctx("pre"), dict(id=GID), x, {})
        time.sleep(0.6)
        self.assertEqual(calls, ["index.json"])
        nso(x / "exefs" / "main", MAIN); pre.thread.join(10)
        self.assertEqual((calls[0], sorted(calls[1:])), ("index.json", sorted([f"{GID}.json.gz", f"{GID}.pso.tsv.gz", "FF1D1C05670DB602.json.gz"])))
        calls.clear(); y = self.t / "never"
        pre = patches.start_prefetch(self.prefetch_ctx("pre2"), dict(id=GID), y, {})
        time.sleep(0.6); pre.stop(); pre.thread.join(5)
        self.assertFalse(pre.thread.is_alive()); self.assertEqual(calls, ["index.json"])

    def test_prepare_waits_reads_progress_and_cancel_stops_background(self):
        # prepare 开头等提前下载：等的时候接着读进度文件（作业层据此发整体进度）；作业取消 → c.check 抛出，后台随即停下，prepare 不往下走
        c = self.prefetch_ctx("pre"); prog = self.t / "progress.tsv"; prog.write_text("")
        seen, checks = [], []
        class Stop(Exception): pass
        def check():
            checks.append(1)
            if len(checks) >= 3: raise Stop()
        c.check = check; c.stage_progress = lambda path, pos, final=False: (seen.append(str(path)), pos)[1]
        patches.start_prefetch(c, dict(id=GID), self.t / "never", {"S2A_PROGRESS": str(prog)})   # exefs/main 永远不来：后台一直等
        pre = c.patch_prefetch
        with self.assertRaises(Stop):
            patches.prepare(c, dict(id=GID), self.t / "never", {"S2A_PROGRESS": str(prog)})
        pre.thread.join(5)
        self.assertFalse(pre.thread.is_alive(), "取消后后台停了")
        self.assertEqual((len(checks), seen), (3, [str(prog)] * 2), "等了两轮、每轮读一次进度文件，第三轮查到取消")

    def test_prefetch_respects_sgrade_off_and_keeps_failure_lines(self):
        # 出包页取消 S 级优化：不起提前下载。下载站不通：提前下载 + prepare 打的字与不提前下载时同一组（不吞黄字），结果同样不挡出包
        c = self.prefetch_ctx("off"); c.r = {"sgrade": False}
        self.assertIsNone(patches.start_prefetch(c, dict(id=GID), self.t, {}))
        shutil.rmtree(self.base)
        def lines(prefetch, private):
            c = self.prefetch_ctx(private); err = io.StringIO()
            with contextlib.redirect_stderr(err):
                if prefetch:
                    patches.start_prefetch(c, dict(id=GID), self.t, {})
                patches.prepare(c, dict(id=GID), self.t, {})
            return sorted(err.getvalue().replace(str(self.t / private), "<P>").splitlines())
        self.assertEqual(lines(True, "pre"), lines(False, "plain"))

    def test_cloud_update_not_downloaded_falls_back_to_snapshot(self):
        # 内置补丁库优先（11-14 维护者）：云端清单说这款的包更新了、但这个包没下下来（下载站只剩清单）→ 用随启动器装的快照里那份，不是一条都不打
        old_g = [dict(self.bundles[f"g/{GID}"][0], name="old.pchtxt")]
        self.snapshot({"b/FF1D1C05670DB602": self.bundles["b/FF1D1C05670DB602"], f"g/{GID}": old_g})
        (self.base / f"g/{GID}.json.gz").unlink()
        dirs = patches.fetch(self.c, dict(id=GID), str(self.exefs))
        self.assertEqual(sorted(Path(d).name for d in dirs), ["fps", "widescreen"])
        ws = (Path(dirs[1]) / "INDEX.tsv").read_text().splitlines()
        self.assertEqual(Path(dict(zip(ws[0].split("\t"), ws[1].split("\t")))["path"]).name, "old.pchtxt")

    def test_cloud_dropped_bundle_is_not_used(self):
        # 云端清单里已经没有的包（上游删了）：快照里有也不用
        self.snapshot({"b/FF1D1C05670DB602": self.bundles["b/FF1D1C05670DB602"]})
        del self.bundles["b/FF1D1C05670DB602"]; shutil.rmtree(self.base); self.base.mkdir(); self.publish()
        dirs = patches.fetch(self.c, dict(id=GID), str(self.exefs))
        self.assertEqual([Path(d).name for d in dirs], ["widescreen"])

    def test_match_for_the_pack_page(self):
        # 出包页 S 级优化（11-13）：解过包（知道构建号）= 这个版本命中几条各类；只命中游戏的按上游路径里的版本号列各支持哪几类
        import cheats
        self.c.library = self.t / "lib"; self.c.library.mkdir(exist_ok=True)
        (self.c.library / "catalog.json").write_text(json.dumps({"games": [{"id": GID, "packages": []}]}))
        self.c.r = {"gameId": GID}
        self.bundles[f"g/{GID}"].append(it(b"v13", "pchtxt", "fps", "1.3.0.pchtxt", [GID], ["AAAABBBBCCCCDDDD"], path=f"G/[{GID}]/1.3.0/60fps.pchtxt"))
        self.bundles[f"g/{GID}"].append(it(b"R\t00\n", "pso", "pso", "2.0.1.tsv", [GID], [], path=f"{GID}/2.0.1.tsv"))   # 管线种子：路径带版本号也不列
        self.publish()
        real = cheats.main_build
        import build   # 解包记录里的显示版本号（出包页写明补丁对应玩家哪一版，11-14）：共用解包目录 extract/unpack.tsv
        sd = self.t / "shared"; (sd / "extract").mkdir(parents=True); (sd / "extract/unpack.tsv").write_text("title_id\tx\ndisplay_version\t1.3.0\n")
        real_sd = build.shared_dir; build.shared_dir = lambda c, g: sd; self.addCleanup(setattr, build, "shared_dir", real_sd)
        try:
            cheats.main_build = lambda c, g: "FF1D1C05670DB602"
            r = patches.match(self.c)
            self.assertEqual((r["build"], r["exact"], r["total"]), ("FF1D1C05670DB602", {"widescreen": 0, "fps": 1, "gfx": 0, "cheat": 1, "mod": 0}, 2))
            import mods   # 玩家导入的 mod 带的代码补丁（11-15）：各 mod 份数相加单列 mod 一类、计入总数（出包页点亮）
            with patch.object(mods, "listing", return_value=[{"name": "A", "code": 2}, {"name": "B", "code": 0}]):
                r2 = patches.match(self.c)
            self.assertEqual((r2["exact"]["mod"], r2["total"]), (2, 4))
            self.assertEqual(r["version"], "1.3.0")
            # 满屏跨版本：这份（FF1D…）没有同版本的满屏补丁，1.0 版的满屏出包时会尝试移植 → 单列 port，不进「不会打入」的 others
            self.assertEqual((r["port"], r["portVersions"]), (True, ["1.0"]))
            self.assertEqual(r["others"], [{"version": "1.3.0", "cats": ["fps"]}])
            cheats.main_build = lambda c, g: ""                                    # 没解过包：不知道版本，精确命中为空，只列各版本
            r = patches.match(self.c)
            self.assertEqual((r["build"], r["total"], r["version"]), ("", 0, ""), "没解过包不报版本号（不知道玩家是哪一版）")
            self.assertEqual((r["port"], r["portVersions"]), (False, []), "没解过包不判移植（同版本的满屏会被说成移植）")
            self.assertEqual([(o["version"], o["cats"]) for o in r["others"]], [("1.0", ["widescreen"]), ("1.3.0", ["fps"])])
            # 旧版库（11-10 前出包）：解包目录已删、catalog 顶层没记版本 → 按包列表取最新更新的显示版本，不退成构建号
            (sd / "extract/unpack.tsv").unlink()
            (self.c.library / "catalog.json").write_text(json.dumps({"games": [{"id": GID, "version": None, "display": "", "packages": [
                {"type": "base", "version": 0, "display": "1.0"}, {"type": "update", "version": 458752, "display": "1.7"},
                {"type": "update", "version": 393216, "display": "1.6"}, {"type": "dlc", "display": ""}]}]}))
            cheats.main_build = lambda c, g: "40506B6C03196447"
            self.assertEqual(patches.match(self.c)["version"], "1.7")
        finally:
            cheats.main_build = real

    def test_boost_counts_packed_patches_and_cheats(self):
        img = self.t / "image"; img.mkdir()
        (img / "cpatch.tsv").write_text("编号\t模块\nfps:a\tmain\nfps:a\tsdk\nwidescreen:b\tmain\ngfx:c\tmain\ncheat:d:1\tmain\n")
        import cheats
        real = cheats.listing
        cheats.listing = lambda c, g: dict(items=[dict(ok=True), dict(ok=True), dict(ok=False)], reason="")
        try:
            self.assertEqual(patches.boost(self.c, dict(id=GID), img), dict(cheats=2, fps=1, widescreen=1, gfx=1))   # 同编号两模块算一份；金手指只数这个版本能开的
        finally:
            cheats.listing = real

    def test_cheats_fetch_reads_the_unified_bundle(self):
        import cheats
        real = cheats.main_build
        cheats.main_build = lambda c, g: "FF1D1C05670DB602"
        try:
            self.c.library = self.t / "lib"; self.c.engine = self.t / "engine"
            got = cheats.fetch(self.c, dict(id=GID))
            d = cheats.cheats_dir(self.c, GID)
            self.assertEqual(got, ["bad1dea/NXCheats"])
            self.assertEqual(sorted(f.name for f in d.glob("*.txt")), ["FF1D1C05670DB602.nxcheats.txt"])   # 库简名同 11-12 起的文件名（玩家已开的开关键不变）
            src = json.loads((d / "sources.json").read_text())["FF1D1C05670DB602.nxcheats.txt"]
            self.assertEqual((src["repo"], src["author"], src["license"]), ("bad1dea/NXCheats", "a", "MIT"))
        finally:
            cheats.main_build = real


if __name__ == "__main__":
    unittest.main()
