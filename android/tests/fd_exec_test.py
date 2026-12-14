#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""手机出包从 App 收原件描述符（android/builder/payload-tools/fd_exec.py），宿主跑：socketpair + SCM_RIGHTS 模拟 App 那端。
期望手写：收到的描述符读出的就是发出去的那份文件；软链名 = 相对路径、指向 /proc/self/fd/<收到的号>、描述符可继承；
清单与描述符个数不符、相对路径往外跳（绝对路径 / ..）、对端没发完就断，都报错不建软链。"""
import importlib.util
import json
import os
import socket
import tempfile
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[1] / 'builder/payload-tools/fd_exec.py'
spec = importlib.util.spec_from_file_location('fd_exec', SRC)
fd_exec = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fd_exec)


class FdExecTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix='fd-exec-'))
        self.app, self.guest = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
        self.addCleanup(self.app.close)
        self.addCleanup(self.guest.close)

    def offer(self, rels, contents, line=None, close=True):
        files = []
        for i, data in enumerate(contents):
            f = self.tmp / f'orig{i}.bin'
            f.write_bytes(data)
            files.append(os.open(f, os.O_RDONLY))
        payload = (json.dumps(rels, ensure_ascii=False) + '\n').encode() if line is None else line
        socket.send_fds(self.app, [payload], files)
        for fd in files:
            os.close(fd)   # 发完 App 那端关掉自己的，guest 收到的是副本
        if close:
            self.app.shutdown(socket.SHUT_WR)

    def test_receive_and_stage(self):
        self.offer(['本体.nsp', 'DLC/附加 1.nsp'], [b'BASE-BYTES', b'DLC-BYTES'])
        pairs = fd_exec.read_offer(self.guest)
        self.assertEqual([r for r, _ in pairs], ['本体.nsp', 'DLC/附加 1.nsp'])
        self.assertEqual([os.pread(fd, 64, 0) for _, fd in pairs], [b'BASE-BYTES', b'DLC-BYTES'])
        stage = self.tmp / 'src'
        fd_exec.stage(pairs, str(stage))
        for rel, fd in pairs:
            self.assertEqual(os.readlink(stage / rel), f'/proc/self/fd/{fd}')
            self.assertTrue(os.get_inheritable(fd), rel)
        print(f'fd_exec: 收到 {len(pairs)} 份、软链与可继承都对')

    def test_count_mismatch(self):
        self.offer(['a.nsp', 'b.nsp'], [b'x'])
        with self.assertRaisesRegex(ValueError, '对不上'):
            fd_exec.read_offer(self.guest)

    def test_bad_relative_paths(self):
        for rel in ('/abs.nsp', '../up.nsp', 'a//b.nsp', './a.nsp', ''):
            with self.assertRaisesRegex(ValueError, '不合法', msg=rel):
                fd_exec.safe_rel(rel)

    def test_peer_hangs_up_early(self):
        self.offer(['a.nsp'], [b'x'], line=b'["a.nsp"', close=True)
        with self.assertRaisesRegex(ValueError, '断开'):
            fd_exec.read_offer(self.guest)


if __name__ == '__main__':
    unittest.main(verbosity=2)
