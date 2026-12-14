#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""随包运行时下载件缓存：命中不联网、未命中才下、哈希不符拒打；期望按规则手写。"""
import hashlib
from pathlib import Path
import socket
import sys
import tempfile
import threading
import unittest
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "launchers/shared"))
import runtime_cache  # noqa: E402
sys.path.insert(0, str(ROOT / "pack/jobs"))
from core import download  # noqa: E402  （打包机下载的实现在作业层，runtime_cache.download 转调它）

GOOD = b"official bytes"
SHA = hashlib.sha256(GOOD).hexdigest()


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.cache = Path(self.tmp.name)
        self.files = dict(runtime_cache.FILES); self.wheels = dict(runtime_cache.WHEELS)
        self.addCleanup(lambda: setattr(runtime_cache, "FILES", self.files)); self.addCleanup(lambda: setattr(runtime_cache, "WHEELS", self.wheels))
        runtime_cache.FILES = {"a.zip": ("https://example.invalid/a.zip", SHA)}
        runtime_cache.WHEELS = {"p": {"x==1": ("x-1.whl", SHA)}}

    def test_hit_does_not_fetch(self):
        (self.cache / "a.zip").write_bytes(GOOD)
        def no_network(url, to): raise AssertionError("命中缓存不该联网")
        self.assertEqual(runtime_cache.fetch_file("a.zip", self.cache, no_network).read_bytes(), GOOD)

    def test_miss_fetches_once_and_then_hits(self):
        calls = []
        def fake(url, to): calls.append(url); Path(to).write_bytes(GOOD)
        runtime_cache.fetch_file("a.zip", self.cache, fake); runtime_cache.fetch_file("a.zip", self.cache, fake)
        self.assertEqual(calls, ["https://example.invalid/a.zip"])

    def test_wrong_hash_rejected_and_removed(self):
        (self.cache / "a.zip").write_bytes(b"tampered")
        with self.assertRaisesRegex(SystemExit, "拒打"): runtime_cache.fetch_file("a.zip", self.cache, lambda u, t: None)
        self.assertFalse((self.cache / "a.zip").exists())

    def test_download_failure_is_named(self):
        def down(url, to): raise OSError("reset")
        with self.assertRaisesRegex(SystemExit, "取不到"): runtime_cache.fetch_file("a.zip", self.cache, down)
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_unpinned_file_rejected(self):
        with self.assertRaisesRegex(SystemExit, "没有钉版哈希"): runtime_cache.fetch_file("other.zip", self.cache)

    def test_wheel_hit_skips_download(self):
        folder = self.cache / "wheels/p"; folder.mkdir(parents=True); (folder / "x-1.whl").write_bytes(GOOD)
        def no_download(*_): raise AssertionError("命中缓存不该下载")
        self.assertEqual(runtime_cache.wheelhouse(["x==1"], "p", no_download, self.cache), folder)

    def test_wheel_miss_downloads_only_missing(self):
        got = []
        def fake(folder, missing): got.append(missing); (folder / "x-1.whl").write_bytes(GOOD)
        runtime_cache.wheelhouse(["x==1"], "p", fake, self.cache); self.assertEqual(got, [["x==1"]])

    def test_wheel_wrong_hash_rejected(self):
        with self.assertRaisesRegex(SystemExit, "拒打"):
            runtime_cache.wheelhouse(["x==1"], "p", lambda f, m: (f / "x-1.whl").write_bytes(b"bad"), self.cache)

    def test_pin_change_requires_table_update(self):
        with self.assertRaisesRegex(SystemExit, "不一致"): runtime_cache.wheelhouse(["x==2"], "p", lambda f, m: None, self.cache)


class RealTables(unittest.TestCase):
    def test_tables_match_requirements_file(self):
        text = (ROOT / "launchers/macos/requirements-runtime.txt").read_text(encoding="utf-8").splitlines()
        pins = {l.strip() for l in text if "==" in l and not l.startswith("#")}
        for platform in ("win_amd64", "macos_arm64"):
            self.assertEqual(set(runtime_cache.WHEELS[platform]), pins, platform)



class Server:
    """本机假服务器：mode = stall（收下请求、一个字节不回）/ short（声明 100 字节只给 10 字节就断）/ ok（给 GOOD）"""
    def __init__(self, mode):
        self.mode, self.sock, self.held = mode, socket.socket(), []
        self.sock.bind(("127.0.0.1", 0)); self.sock.listen(8)
        self.url = "http://127.0.0.1:%d/a.zip" % self.sock.getsockname()[1]
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                return
            conn.recv(65536)
            if self.mode == "stall":
                self.held.append(conn); continue   # 连接留着不关、不回：客户端只能靠超时出来
            body = GOOD if self.mode == "ok" else GOOD[:10]
            length = len(GOOD) if self.mode == "ok" else 100
            conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n" % length + body); conn.close()

    def close(self):
        self.sock.close()
        for c in self.held: c.close()


class Download(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.dest = Path(self.tmp.name) / "a.zip"

    def test_stalled_server_gives_up_and_reports(self):
        # 12-06 Windows 出包机：连上了一个字节不给，urlretrieve 的 .part 停在 0 字节一直挂着。期望：timeout=1、tries=2 → 报错（试了 2 次），地址在报错里，不留文件
        # 判「报错返回」不判秒数（12-07：原判 <6 秒，门禁机进程树停顿几秒就假红）。假服务器一直攥着连接到收尾，超时不生效时 download 一直挂着 →
        #   60 秒防挂死上限到点、线程还活着 → 红
        srv = Server("stall"); self.addCleanup(srv.close)
        box = {}
        def run():
            try:
                download(srv.url, self.dest, timeout=1, tries=2)
            except BaseException as error:
                box["error"] = error
        t = threading.Thread(target=run, daemon=True); t.start(); t.join(60)
        self.assertFalse(t.is_alive(), "download 没按超时返回")
        self.assertIsInstance(box.get("error"), OSError)
        self.assertIn(srv.url, str(box["error"])); self.assertIn("2 次", str(box["error"]))
        self.assertFalse(self.dest.exists())

    def test_old_urlretrieve_hangs_on_same_server(self):
        # 反证：同一个假服务器，原先的 urlretrieve 4 秒后还挂着（不是假服务器自己会断）
        srv = Server("stall"); self.addCleanup(srv.close)
        def old():
            try:
                urllib.request.urlretrieve(srv.url, self.dest)
            except OSError:   # 收尾关假服务器时它才断开，不是自己超时
                pass
        t = threading.Thread(target=old, daemon=True); t.start(); t.join(4)
        self.assertTrue(t.is_alive())

    def test_truncated_body_is_an_error(self):
        srv = Server("short"); self.addCleanup(srv.close)
        with self.assertRaises(OSError):
            download(srv.url, self.dest, timeout=2, tries=2)
        self.assertFalse(self.dest.exists())

    def test_ok(self):
        srv = Server("ok"); self.addCleanup(srv.close)
        self.assertEqual(download(srv.url, self.dest, timeout=2).read_bytes(), GOOD)

if __name__ == "__main__":
    unittest.main()
