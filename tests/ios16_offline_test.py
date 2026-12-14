#!/usr/bin/env python3
"""iOS 16 离线着色器回归。外部编译器、链接器与 clonefile 均用替身。"""
import contextlib
import ctypes
import io
import os
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'translator'))
import gl_shaders as gl
import vk_shaders as vk
import spirv_msl as xc


class Targets(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.spv = self.root / 'test.spv'
        self.spv.write_bytes(struct.pack('<7I', xc.MAGIC, 0x10000, 0, 8, 0, (2 << 16) | 17, 60))
        self.commands = []

    def fake(self, cmd, **kwargs):
        self.commands.append(cmd)
        out = ''
        if '--reflect' in cmd:
            out = '{"entryPoints":[{"mode":"comp","name":"main"}]}'
        elif '--output' in cmd:
            name = cmd[cmd.index('--rename-entry-point') + 2]
            Path(cmd[cmd.index('--output') + 1]).write_text(f'kernel void {name}() {{}}')
        elif '-o' in cmd:
            Path(cmd[cmd.index('-o') + 1]).write_bytes(b'compiled')
        return subprocess.CompletedProcess(cmd, 0, out, '')

    def test_platform_selection(self):
        from ios_metal import compat_requested
        for values, expected in [({}, False), ({'S2A_IOS16': '1'}, False),
                                 ({'S2A_IOS_COMPAT_MIN': '16.3'}, True),
                                 ({'S2A_IOS_COMPAT_MIN': '16.3', 'S2A_APPLE_OS': 'tvos'}, False),
                                 ({'S2A_IOS_COMPAT_MIN': '16.3', 'S2A_PACK_PLAT': 'macos'}, False),
                                 ({'S2A_IOS_COMPAT_MIN': '16.3', 'S2A_DIRECT_TARGETS': 'android'}, False)]:
            with self.subTest(env=values), mock.patch.dict(os.environ, values, clear=True):
                self.assertEqual(compat_requested(), expected)

    def test_versions(self):
        with mock.patch.object(subprocess, 'run', self.fake):
            for compat in (False, True, False):
                row = xc.translate(str(self.spv), str(self.root), str(self.root), ios16=compat)
                self.assertTrue(Path(row[3][0]).exists())
        self.assertEqual([c[c.index('--msl-version') + 1] for c in self.commands if '--msl' in c],
                         ['30100', '30000', '30100'])

    def test_atomic(self):
        self.spv.write_bytes(self.spv.read_bytes() + struct.pack('<6I', (6 << 16) | 60, 1, 2, 3, 4, 5))
        with mock.patch.object(subprocess, 'run', self.fake):
            xc.translate(str(self.spv), str(self.root), str(self.root))
            with self.assertRaisesRegex(SystemExit, 'OpImageTexelPointer'):
                xc.translate(str(self.spv), str(self.root), str(self.root), ios16=True)

    def offline(self, plat, compat, unity=1, msl='kernel void s0000000000000001() {}'):
        out = self.root / plat
        (out / 'msl').mkdir(parents=True, exist_ok=True)
        (out / 'gal.idx').touch()
        (out / 'msl/0000000000000001.metal').write_text(msl)
        go = str(ROOT / 'graphics/metal/tools/gal_offline.py')
        env = dict(J='1', GAL_UNITY_N=str(unity), GAL_XC_DONE='1', GAL_AIR_CACHE=str(self.root / 'cache'),
                   GAL_LINK_MEM_GB='1', GAL_COMP_MEM_GB='1', S2A_IOS_COMPAT_MIN=compat)
        def link(cmd, **kw):
            self.fake(cmd)
            return mock.Mock(pid=1, returncode=0, communicate=lambda **kw: ('', ''))
        self.commands.clear()
        libc = mock.Mock(clonefile=lambda src, dst, flags: 0 if shutil.copyfile(src, dst) else 1)
        with mock.patch.dict(os.environ, env, clear=True), mock.patch.object(sys, 'argv', [go, str(self.root), str(out), plat]), \
             mock.patch.object(ctypes, 'CDLL', return_value=libc), mock.patch.object(subprocess, 'run', self.fake), \
             mock.patch.object(subprocess, 'Popen', link), contextlib.redirect_stdout(io.StringIO()):
            runpy.run_path(go)
        return [cmd for cmd in self.commands if '-c' in cmd]

    def test_target_roundtrip(self):
        for n in (1, 48):
            with self.subTest(unity=n):
                normal, = self.offline('ios', '', n)
                self.assertIn('-fmetal-math-mode=relaxed', normal)
                compat, = self.offline('ios', '16.3', n)
                for flag in ('-std=metal3.0', '-mios-version-min=16.3', '-fno-fast-math', '-fpreserve-invariance'):
                    self.assertIn(flag, compat)
                self.assertNotIn('-fmetal-math-mode=relaxed', compat)
                self.assertEqual([], self.offline('ios', '', n))
                self.assertEqual([], self.offline('ios', '16.3', n))
                mac, = self.offline('macos', '16.3', n)
                self.assertNotIn('-std=metal3.0', mac)
                self.assertIn('-fmetal-math-mode=relaxed', mac)

    def test_gl_targets(self):
        from ios_metal import COMPAT_FLAGS
        with mock.patch.object(subprocess, 'run', self.fake), mock.patch.object(gl, 'IOS16', True):
            source = gl.gl_msl(self.spv, str(self.root), 'x', 'gl_x_c')[3][0]
            row = dict(key='x', function='gl_x_c', spv=str(self.spv), msl=source, source='test')
            for sdk, flags in [('macosx', ['-mmacosx-version-min=15.0']), ('iphoneos', COMPAT_FLAGS)]:
                self.assertIsNone(gl.compile_msl(('x', row, sdk, flags), str(self.root))[3])
            metal = [c for c in self.commands if '-c' in c]
            self.assertIn(source, metal[0])
            self.assertNotIn('-std=metal3.0', metal[0])
            self.assertIn('-std=metal3.0', metal[1])
            self.assertTrue(any(a.endswith('.ios16.metal') for a in metal[1]))
            self.spv.write_bytes(self.spv.read_bytes() + struct.pack('<6I', (6 << 16) | 60, 1, 2, 3, 4, 5))
            self.assertIn('OpImageTexelPointer', gl.compile_msl(('x', row, 'iphoneos', COMPAT_FLAGS), str(self.root))[3])

    def test_vk_targets(self):
        from ios_metal import COMPAT_FLAGS
        mac, ios = self.root / 'mac', self.root / 'ios'
        argv = ['vk_shaders.py', str(self.root), str(mac), '--ios', str(ios)]
        out = io.StringIO()
        with mock.patch.object(subprocess, 'run', self.fake), mock.patch.object(sys, 'argv', argv), \
             mock.patch.object(vk, 'spirv_files', lambda r: [str(self.spv)]), mock.patch.object(vk, 'IOS16', True), \
             mock.patch.object(vk, 'IOS_FLAGS', COMPAT_FLAGS), contextlib.redirect_stdout(out):
            vk.main()
            self.assertEqual([c[c.index('--msl-version') + 1] for c in self.commands if '--msl' in c], ['30100', '30000'])
            self.assertTrue((ios / 'vk/vk_shaders.metallib').is_file())
            self.spv.write_bytes(self.spv.read_bytes() + struct.pack('<6I', (6 << 16) | 60, 1, 2, 3, 4, 5))
            vk.main()
            self.assertTrue((mac / 'vk/vk_shaders.metallib').is_file())
            self.assertFalse((ios / 'vk/vk_shaders.metallib').exists())
            self.assertIn('OpImageTexelPointer', out.getvalue())

    def test_vk_same_directory(self):
        args = ['vk_shaders.py', '--header-only', str(self.root), '--ios', str(self.root / 'sub/..')]
        with mock.patch.object(sys, 'argv', args), mock.patch.object(subprocess, 'run', self.fake):
            with self.assertRaisesRegex(SystemExit, '输出目录不能相同'):
                vk.main()
        self.assertFalse((self.root / 'vk').exists())

    def test_buffer_atomic(self):
        msl = 'kernel void s0000000000000001(device atomic_uint* counter) { atomic_fetch_add_explicit(counter, 1u, memory_order_relaxed); }'
        self.assertEqual(len(self.offline('ios', '16.3', msl=msl)), 1)
        named = msl.replace('counter', 'tex_atomic')
        self.assertEqual(len(self.offline('ios', '16.3', msl=named)), 1)
        with self.assertRaisesRegex(SystemExit, '图像原子'):
            self.offline('ios', '16.3', msl=named.replace('device atomic_uint', 'texture2d<uint> tex, device atomic_uint'))

    def test_pretranslated_atomic(self):
        with self.assertRaisesRegex(SystemExit, '图像原子'):
            self.offline('ios', '16.3', msl='kernel void s0000000000000001() { tex.atomic_fetch_add(p, v); }')
        self.assertFalse(any('-c' in c for c in self.commands))


if __name__ == '__main__':
    unittest.main()
