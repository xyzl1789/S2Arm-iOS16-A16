#!/usr/bin/env python3
"""指针认证去密钥（改写器 pac_strip / 改写点 ldra，#2542 / #2612）契约：合成 NSO 放进每类指针认证指令，核改写后的字。
期望字按 ARM 架构手册逐字段手编（注释写字段），不调改写器的编码宏、不跑改写器求期望。

  提示空间（hint #7/8/10/12/14/24–31：xpaclri、pacia1716 类、autia1716 类、paciaz…autibsp）→ nop D503201F
  数据处理单源 pacia…autdb / paciza…autdzb / xpaci / xpacd → nop（寄存器不变）
  retaa / retab → ret D65F03C0；braa(z) / brab(z) → br Xn；blraa(z) / blrab(z) → blr Xn
  ldraa / ldrab：正偏移 → ldr（无符号缩放）；负偏移 ≥ -256 → ldur；回写且偏移在 [-256, 255] → ldr 前变址；
    其余（负偏移 < -256、回写偏移超范围）原位换 B 进补丁岛：sub/add 算地址 + ldr [Xd] + 跳回下一条
  不是指针认证的同族编码（bti、yield、nop、rbit、ret x1）原样
  苹果、安卓同一结果（改写器只有一套方案）
"""
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('corpus', ROOT / 'tests/rewrite_corpus/run.py')
corpus = importlib.util.module_from_spec(spec)
spec.loader.exec_module(corpus)

NOP = 0xD503201F
# (原字, 期望字, 说明)：期望字 None = 进补丁岛，见 ISLAND
CASES = [
    # 提示空间 HINT = D503201F | CRm:op2 << 5
    (0xD50320FF, NOP, 'xpaclri (hint #7)'),
    (0xD503211F, NOP, 'pacia1716 (hint #8)'),
    (0xD503215F, NOP, 'pacib1716 (hint #10)'),
    (0xD503219F, NOP, 'autia1716 (hint #12)'),
    (0xD50321DF, NOP, 'autib1716 (hint #14)'),
    (0xD503231F, NOP, 'paciaz (hint #24)'),
    (0xD503233F, NOP, 'paciasp (hint #25)'),
    (0xD503235F, NOP, 'pacibz (hint #26)'),
    (0xD503237F, NOP, 'pacibsp (hint #27)'),
    (0xD503239F, NOP, 'autiaz (hint #28)'),
    (0xD50323BF, NOP, 'autiasp (hint #29)'),
    (0xD50323DF, NOP, 'autibz (hint #30)'),
    (0xD50323FF, NOP, 'autibsp (hint #31)'),
    # 数据处理单源 DAC10000 | opcode << 10 | Rn << 5 | Rd
    (0xDAC10130, NOP, 'pacia x16, x9 (op 0)'),
    (0xDAC107E1, NOP, 'pacib x1, sp (op 1)'),
    (0xDAC10862, NOP, 'pacda x2, x3 (op 2)'),
    (0xDAC10CA4, NOP, 'pacdb x4, x5 (op 3)'),
    (0xDAC113FE, NOP, 'autia x30, sp (op 4)'),
    (0xDAC114E6, NOP, 'autib x6, x7 (op 5)'),
    (0xDAC11928, NOP, 'autda x8, x9 (op 6)'),
    (0xDAC11D6A, NOP, 'autdb x10, x11 (op 7)'),
    (0xDAC123EC, NOP, 'paciza x12 (op 8, Rn 31)'),
    (0xDAC127ED, NOP, 'pacizb x13 (op 9)'),
    (0xDAC12BEE, NOP, 'pacdza x14 (op 10)'),
    (0xDAC12FEF, NOP, 'pacdzb x15 (op 11)'),
    (0xDAC133F0, NOP, 'autiza x16 (op 12)'),
    (0xDAC137F1, NOP, 'autizb x17 (op 13)'),
    (0xDAC13BF3, NOP, 'autdza x19 (op 14)'),
    (0xDAC13FF4, NOP, 'autdzb x20 (op 15)'),
    (0xDAC143FE, NOP, 'xpaci x30 (op 16)'),
    (0xDAC147E0, NOP, 'xpacd x0 (op 17)'),
    # 返回 / 跳转 / 调用：RET = D65F0000 | Rn << 5；BR = D61F0000 | Rn << 5；BLR = D63F0000 | Rn << 5
    (0xD65F0BFF, 0xD65F03C0, 'retaa → ret'),
    (0xD65F0FFF, 0xD65F03C0, 'retab → ret'),
    (0xD61F087F, 0xD61F0060, 'braaz x3 → br x3'),
    (0xD61F0C9F, 0xD61F0080, 'brabz x4 → br x4'),
    (0xD71F08A6, 0xD61F00A0, 'braa x5, x6 → br x5'),
    (0xD71F0CFF, 0xD61F00E0, 'brab x7, sp → br x7'),
    (0xD63F091F, 0xD63F0100, 'blraaz x8 → blr x8'),
    (0xD63F0D3F, 0xD63F0120, 'blrabz x9 → blr x9'),
    (0xD73F094B, 0xD63F0140, 'blraa x10, x11 → blr x10'),
    (0xD73F0D9F, 0xD63F0180, 'blrab x12, sp → blr x12'),
    # LDRAA/LDRAB = F8200400 | M << 23 | S << 22 | imm9 << 12 | W << 11 | Rn << 5 | Rt，偏移 = SignExtend(S:imm9) × 8
    # LDR (imm, 无符号) = F9400000 | imm12 << 10；LDUR = F8400000 | imm9 << 12；LDR 前变址 = F8400C00 | imm9 << 12
    (0xF8202420, 0xF9400820, 'ldraa x0, [x1, #16] → ldr x0, [x1, #16]'),
    (0xF8BFF462, 0xF947FC62, 'ldrab x2, [x3, #4088] → ldr x2, [x3, #4088]'),
    (0xF87FF7E4, 0xF85F83E4, 'ldraa x4, [sp, #-8] → ldur x4, [sp, #-8]'),
    (0xF87E04C5, 0xF85000C5, 'ldraa x5, [x6, #-256] → ldur x5, [x6, #-256]'),
    (0xF87FED6A, 0xF85F0D6A, 'ldraa x10, [x11, #-16]! → ldr x10, [x11, #-16]!'),
    (0xF8A1FDAC, 0xF84F8DAC, 'ldrab x12, [x13, #248]! → ldr x12, [x13, #248]!'),
    (0xF87DF507, None, 'ldraa x7, [x8, #-264]（负偏移超 ldur）'),
    (0xF8600529, None, 'ldraa x9, [x9, #-4096]（Rt == Rn，lsl #12）'),
    (0xF8220DEE, None, 'ldraa x14, [x15, #256]!（回写超前变址）'),
    (0xF87C0FE0, None, 'ldraa x0, [sp, #-512]!（回写、sp 基址）'),
    # 不是指针认证：原样
    (0xD503241F, 0xD503241F, 'bti (hint #32) 不动'),
    (0xD503203F, 0xD503203F, 'yield 不动'),
    (0xDAC00020, 0xDAC00020, 'rbit x0, x1 不动'),
    (0xD65F0020, 0xD65F0020, 'ret x1 不动'),
]
# 补丁岛期望（ADD imm = 91000000 | sh << 22 | imm12 << 10 | Rn << 5 | Rd；SUB imm = D1000000 | …；LDR [Xn] = F9400000 | Rn << 5 | Rt）
ISLAND = {
    0xF87DF507: [0xD1042107, 0xF94000E7],   # sub x7, x8, #264；ldr x7, [x7]
    0xF8600529: [0xD1400529, 0xF9400129],   # sub x9, x9, #1, lsl #12；ldr x9, [x9]
    0xF8220DEE: [0x910401EF, 0xF94001EE],   # add x15, x15, #256；ldr x14, [x15]
    0xF87C0FE0: [0xD10803FF, 0xF94003E0],   # sub sp, sp, #512；ldr x0, [sp]
}


def main():
    native = Path(os.environ['REW']).resolve()
    code = [w for w, _, _ in CASES] + [0xD65F03C0]
    bad, n = [], 0
    with tempfile.TemporaryDirectory(prefix='rewrite-pac-') as tmp:
        root = Path(tmp)
        try:
            src = root / 'main.nso'
            corpus.nso(code, {}, 4 * len(code), str(src))
            results = {}
            for target in ('apple', 'android'):
                out = root / target
                r = subprocess.run([str(native), str(src), str(out), 'main'], env=dict(os.environ, S2A_TARGET=target),
                                   capture_output=True, text=True, timeout=120)
                if r.returncode != 0:
                    bad.append(f'{target}: 退出码 {r.returncode}\n{r.stdout[-1500:]}{r.stderr[-500:]}')
                    continue
                patched = (out / 'main.patched.bin').read_bytes()
                word = lambda a: struct.unpack_from('<I', patched, a)[0]
                got = []
                for i, (orig, want, what) in enumerate(CASES):
                    at = 0x100 + 4 * i
                    w = word(at)
                    if want is not None:
                        ok = w == want
                        got.append(w)
                    else:
                        t = corpus.b_target(w, at)
                        body = [word(t), word(t + 4)] if t is not None and t + 12 <= len(patched) else None
                        back = corpus.b_target(word(t + 8), t + 8) if body else None
                        ok = body == ISLAND[orig] and back == at + 4
                        got.append((body, back))
                    n += 1
                    if not ok:
                        bad.append(f'{target} {what}: 原字 {orig:08X} 期望 {want and f"{want:08X}" or ISLAND[orig]} 实得 {w:08X} {got[-1] if want is None else ""}')
                results[target] = got
                if '🔴' in r.stdout or r.stderr:
                    bad.append(f'{target}: 改写日志有红\n{r.stdout[-800:]}{r.stderr[-400:]}')
            if len(results) == 2 and results['apple'] != results['android']:
                bad.append('苹果与安卓改写结果不同')
        finally:
            shutil.rmtree(corpus.T, ignore_errors=True)
    if bad:
        raise SystemExit('🔴 指针认证去密钥不符：\n' + '\n'.join(bad))
    print(f'指针认证去密钥：{len(CASES)} 种编码 × 苹果 / 安卓 = {n} 处全部符合（其中补丁岛 {len(ISLAND)} 种、不动对照 4 种）')


if __name__ == '__main__':
    main()
