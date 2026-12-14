#!/usr/bin/env python3
"""震动句柄个数清零（改写器 sdk_vib_count，D-4Q6P）契约：合成 sdk 导出 nn::hid::GetVibrationDeviceHandles 外层，核三条换字。
期望字按 ARM 架构手编，不调改写器的编码宏。

  入口与已知形状逐字相同（bl 目标不论）→ 改：
    +0x10  mov w8, w1        2A0103E8  →  stur wzr, [x29, #-4]   B81FC3BF（STUR 32 位：B8000000 | imm9 0x1FC << 12 | Rn 29 << 5 | Rt 31）
    +0x18  sub x1, x29, #4   D10013A1  →  mov w2, w1             2A0103E2（ORR w2, wzr, w1）
    +0x1c  mov w2, w8        2A0803E2  →  sub x1, x29, #4        D10013A1
    其余 11 条（含 bl）原样；统计记 sdk_vib_count
  形状不同（栈帧 0x20）→ 入口原样、统计记 sdk_vib_skip，不算缺口
  苹果、安卓出包都改（缺陷在 SDK 里，与平台无关）
"""
import os
from pathlib import Path
import shutil
import struct
import subprocess
import importlib.util

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('corpus', ROOT / 'tests/rewrite_corpus/run.py')
corpus = importlib.util.module_from_spec(spec)
spec.loader.exec_module(corpus)
NAME = b'_ZN2nn3hid25GetVibrationDeviceHandlesEPNS0_21VibrationDeviceHandleEiRKjNS_4util10BitFlagSetILi32ENS0_12NpadStyleTagEEE'
FRAME = {'known': ('#0x10', True), 'frame20': ('#0x20', False)}
PATCH = {0x10: 0xB81FC3BF, 0x18: 0x2A0103E2, 0x1C: 0xD10013A1}


def build(path, frame):
    asm = f"""
      nop
.org 0x500
detail:
      ret
.org 0x600   // 合成语料整体后移 0x100（同 rewrite_sainit_test），函数落在 0x700
      stp x29, x30, [sp, #-0x10]!
      mov x29, sp
      sub sp, sp, {FRAME[frame][0]}
      ldr w9, [x2]
      mov w8, w1
      and x4, x3, #0xffffffff
      sub x1, x29, #4
      mov w2, w8
      mov w3, w9
      bl detail
      ldur w0, [x29, #-4]
      mov sp, x29
      ldp x29, x30, [sp], #0x10
      ret
"""
    words = corpus.assemble('vib-' + frame, asm)
    corpus.nso(words, {}, len(words) * 4, str(path))
    raw = bytearray(path.read_bytes())
    ro_file = 0x1100
    struct.pack_into('<i', raw, ro_file + 4, 0x300)
    for off, tag, value in ((0x300, 6, 0x1400), (0x310, 5, 0x1600), (0x320, 0, 0)):
        struct.pack_into('<QQ', raw, ro_file + off, tag, value)
    raw[ro_file + 0x601:ro_file + 0x602 + len(NAME)] = NAME + b'\0'
    struct.pack_into('<IBBHQQ', raw, ro_file + 0x418, 1, 2, 0, 1, 0x700, 0x38)
    path.write_bytes(raw)
    return [struct.unpack_from('<I', raw, 0x100 + 0x700 + 4 * k)[0] for k in range(14)]


def check(out, orig, known, stdout):
    patched = (out / 'sdk.patched.bin').read_bytes()
    got = [struct.unpack_from('<I', patched, 0x700 + 4 * k)[0] for k in range(14)]
    assert orig[4] == 0x2A0103E8 and orig[6] == 0xD10013A1 and orig[7] == 0x2A0803E2, '夹具形状不是样本那段'
    want = [PATCH.get(4 * k, w) if known else w for k, w in enumerate(orig)]
    assert got == want, [hex(x) for x in got]
    assert ('sdk_vib_count' in stdout) == known and ('sdk_vib_skip' in stdout) == (not known), stdout[-400:]


def main():
    native = Path(os.environ['REW']).resolve()
    n = 0
    import tempfile
    with tempfile.TemporaryDirectory(prefix='rewrite-vib-') as tmp:
        root = Path(tmp)
        try:
            for frame, (_, known) in FRAME.items():
                src = root / 'sdk.nso'
                orig = build(src, frame)
                for target in ('apple', 'android'):
                    env = dict(os.environ, S2A_TARGET=target)
                    out = root / 'out'
                    if out.exists():
                        shutil.rmtree(out)
                    r = subprocess.run([str(native), str(src), str(out), 'sdk'], env=env, capture_output=True, text=True, timeout=60)
                    assert r.returncode == 0 and not r.stderr, (frame, target, r.stdout[-600:], r.stderr)
                    check(out, orig, known, r.stdout)
                    n += 1
        finally:
            shutil.rmtree(corpus.T, ignore_errors=True)
    print(f'震动句柄个数清零：{n} 组（已知形状 / 栈帧不同 × 苹果 / 安卓）全部符合')


if __name__ == '__main__':
    main()
