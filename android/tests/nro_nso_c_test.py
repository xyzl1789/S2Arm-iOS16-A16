#!/usr/bin/env python3
"""安卓运行时现场改写的 NRO → NSO 头转换（android/native/nro_nso.c）与出包侧 runtime/rewriter/nro_to_nso.py（parse + to_nso）逐字节对拍。

期望值由 Python 真值算（不跑被测 C）：
  ① 合成 NRO 三份（android/tests/synth_nro.py：bss 0x1000 / bss 0 / 另一个构建号）→ C 出的 NSO 与 to_nso 逐字节相同、bss 相同；
  ② 有真 NRO 样本时（环境 S2A_NRO_SAMPLES 指一个目录，里面的 *.nro 逐个比；不进仓库）同样逐字节相同，没给就打「未比真样本」；
  ③ 坏 NRO 五种（缺 NRO0 / 头里大小不符 / 三段不连续 / 段没按 4 KB 对齐 / MOD0 偏移处没有 MOD0）：Python parse 抛错，C 也必须拒（退出 2）；
负对照：C 里去掉「构建号拷进 NSO 头」那一行重编，① 必须比出不同（证明对拍真在比字节）。"""
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'runtime/rewriter'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import nro_to_nso  # noqa: E402
import synth_nro  # noqa: E402

HARNESS = r'''
#include "nro_nso.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    if (argc != 3) return 3;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 3;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(n ? n : 1); if (fread(b, 1, n, f) != (size_t)n) return 3; fclose(f);
    unsigned char *out; size_t on; unsigned long long bss; char err[200];
    int r = s2a_nro_to_nso(b, (size_t)n, &out, &on, (uint64_t *)&bss, err, sizeof err);
    if (r) { fprintf(stderr, "拒：%s\n", err); return 2; }
    f = fopen(argv[2], "wb"); fwrite(out, 1, on, f); fclose(f);
    printf("%#llx\n", bss); return 0;
}
'''


def compile_tool(work, source, name):
    exe = work / name
    (work / 'harness.c').write_text(HARNESS)
    cc = os.environ.get('CC', 'cc')
    subprocess.run([cc, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', str(source.parent), str(work / 'harness.c'), str(source),
                    '-o', str(exe)], check=True)
    return exe


def c_convert(exe, nro, work):
    src, dst = work / 'in.nro', work / 'out.nso'
    src.write_bytes(nro)
    dst.unlink(missing_ok=True)
    r = subprocess.run([str(exe), str(src), str(dst)], capture_output=True, text=True)
    return r.returncode, (dst.read_bytes() if r.returncode == 0 else None), r.stdout.strip()


def py_convert(nro):
    segs, bss = nro_to_nso.parse(nro, 'sample')
    return nro_to_nso.to_nso(nro, segs, bss), bss


def bad_variants(good):
    out = {}
    b = bytearray(good); b[0x10:0x14] = b'XXXX'; out['缺 NRO0'] = bytes(b)
    b = bytearray(good); struct.pack_into('<I', b, 0x18, len(good) + 0x1000); out['头里大小不符'] = bytes(b)
    b = bytearray(good); struct.pack_into('<I', b, 0x28, 0x1800); out['三段不连续'] = bytes(b)
    b = bytearray(good); struct.pack_into('<I', b, 0x38, 0x800); out['bss 没按 4 KB 对齐'] = bytes(b)
    b = bytearray(good); struct.pack_into('<I', b, 4, 0x1008); out['MOD0 偏移处没有 MOD0'] = bytes(b)
    return out


def main():
    source = ROOT / 'android/native/nro_nso.c'
    samples = [('合成 bss 0x1000', synth_nro.build()), ('合成 bss 0', synth_nro.build(bss=0)),
               ('合成 另一个构建号', synth_nro.build(build_id=b'\x01\x02another-build'))]
    real_dir = os.environ.get('S2A_NRO_SAMPLES')
    real = sorted(Path(real_dir).glob('*.nro')) if real_dir else []
    samples += [('真样本 ' + p.name[:12], p.read_bytes()) for p in real]
    fails = 0
    with tempfile.TemporaryDirectory(prefix='nro-nso-') as tmp:
        work = Path(tmp)
        exe = compile_tool(work, source, 'nro_nso')
        for name, nro in samples:
            want, bss = py_convert(nro)
            rc, got, got_bss = c_convert(exe, nro, work)
            ok = rc == 0 and got == want and int(got_bss, 16) == bss
            print(f"{'✓' if ok else '✗'} {name}（{len(nro):#x} 字节）：期望 NSO {len(want):#x} 字节、bss {bss:#x} → C 退出 {rc}、"
                  f"{'逐字节相同' if got == want else '不同'}、bss {got_bss}")
            fails += not ok
        if not real:
            print('未比真样本：没给 S2A_NRO_SAMPLES（*.nro 目录）')
        for name, nro in bad_variants(synth_nro.build()).items():
            try:
                py_convert(nro); py_rejects = False
            except (ValueError, struct.error):
                py_rejects = True
            rc, _, _ = c_convert(exe, nro, work)
            ok = py_rejects and rc == 2
            print(f"{'✓' if ok else '✗'} 坏 NRO「{name}」：期望 Python 拒、C 退出 2 → Python {'拒' if py_rejects else '收'}、C 退出 {rc}")
            fails += not ok
        # 负对照：去掉构建号拷贝（反证输出包进标记，门禁红步摘要据此剔除按设计红出的行）
        print('【负对照开始】C 去掉「构建号拷进 NSO 头」重编，对拍必须比出不同', flush=True)
        text = source.read_text()
        anchor = 'memcpy(nso + 0x40, nro + 0x40, 0x20);'
        assert text.count(anchor) == 1, '负对照锚点挪了'
        mutant_dir = work / 'mutant'; mutant_dir.mkdir()
        shutil.copy(ROOT / 'android/native/nro_nso.h', mutant_dir)
        (mutant_dir / 'nro_nso.c').write_text(text.replace(anchor, ''))
        bad = compile_tool(mutant_dir, mutant_dir / 'nro_nso.c', 'nro_nso_mutant')
        want, _ = py_convert(samples[0][1])
        rc, got, _ = c_convert(bad, samples[0][1], work)
        caught = got != want
        print(f"{'✓' if caught else '✗'} 负对照（C 去掉构建号拷贝）：期望对拍比出不同 → {'比出不同' if caught else '仍然相同（对拍没在比字节）'}")
        print('【负对照结束】', flush=True)
        fails += not caught
    print(f"NRO→NSO C / Python 对拍：{len(samples)} 份样本（真样本 {len(real)} 份）+ 5 种坏 NRO + 1 个负对照，{'全绿' if not fails else f'{fails} 项红'}")
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
