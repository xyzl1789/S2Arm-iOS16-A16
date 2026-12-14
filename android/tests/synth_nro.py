#!/usr/bin/env python3
"""合成 NRO（不含游戏代码 / 数据）：安卓运行时现场改写的单测夹具。
用法：synth_nro.py <输出.nro> [--bss 0x1000] [--build-id 文本]
骨架同 android/tools/selftest_nso.py（代码从 0x100 起，每个函数「一条要改写的指令; ret」；MOD0 + eh_frame_hdr 一条 FDE 覆盖代码；
动态段带 DT_SYMTAB / DT_STRTAB 与一个导出函数），外面套 NRO 头（switchbrew NRO：+0x4 MOD0 偏移、+0x10 'NRO0'、+0x18 大小、
+0x20 三段（偏移, 大小）、+0x38 bss、+0x40 构建号、+0x68 api 信息 / 动态串表 / 动态符号表（相对 ro））。
代码字从 0x100 起，NRO 头占 [0x4, 0x80)，与改写器 scan() 跳过的范围一致。"""
import argparse
import struct

RET = 0xd65f03c0
# mrs x0,tpidr_el0; msr tpidr_el0,x0; mrs x0,tpidrro_el0; mov x18,x0; add x0,x18,#8; svc #1（各接 ret）
CODE = [0xd53bd040, RET, 0xd51bd040, RET, 0xd53bd060, RET,
        0xaa0003f2, RET, 0x91002240, RET, 0xd4000021, RET]
TEXT, RO, DATA = 0, 0x1000, 0x2000
SEG = 0x1000


def build(bss=0x1000, build_id=b'S2A-nro-synth'):
    text = bytearray(SEG)
    struct.pack_into('<II', text, 0, 0x14000040, RO)          # b +0x100；text[4] = MOD0 偏移
    struct.pack_into('<%dI' % len(CODE), text, 0x100, *CODE)
    ro = bytearray(SEG)
    EH, EF, DYN, SYM, STR = 0x100, 0x200, 0x300, 0x340, 0x400
    struct.pack_into('<4sIIIii', ro, 0, b'MOD0', DYN, 0, 0, EH, EH + 0x20)
    struct.pack_into('<BBBBiIii', ro, EH, 1, 0x1B, 0x03, 0x3B, (RO + EF) - (RO + EH + 4), 1,
                     0x100 - (RO + EH), (RO + EF + 0x18) - (RO + EH))
    ro[EF:EF + 0x18] = struct.pack('<II', 0x14, 0) + bytes([1]) + b'zR\0' + bytes([4, 0x78, 30, 1, 0x1B]) + bytes(7)
    f = RO + EF + 0x18
    struct.pack_into('<IIii', ro, EF + 0x18, 0x10, (f + 4) - (RO + EF), 0x100 - (f + 8), 4 * len(CODE))
    strings = b'\0s2a_synth_fn\0'
    syms = struct.pack('<IBBHQQ', 0, 0, 0, 0, 0, 0) + struct.pack('<IBBHQQ', 1, 0x12, 0, 1, 0x100, 8)
    ro[SYM:SYM + len(syms)] = syms
    ro[STR:STR + len(strings)] = strings
    ro[DYN:DYN + 0x30] = struct.pack('<QQQQQQ', 6, RO + SYM, 5, RO + STR, 0, 0)   # DT_SYMTAB, DT_STRTAB, DT_NULL
    data = bytearray(SEG)
    nro = text + ro + data
    struct.pack_into('<4sIII', nro, 0x10, b'NRO0', 0, len(nro), 0)
    struct.pack_into('<IIIIII', nro, 0x20, TEXT, SEG, RO, SEG, DATA, SEG)
    struct.pack_into('<II', nro, 0x38, bss, 0)
    nro[0x40:0x60] = build_id.ljust(0x20, b'\0')[:0x20]
    struct.pack_into('<IIIIII', nro, 0x68, 0, 0, STR, len(strings), SYM, len(syms))   # api 信息 / 动态串表 / 动态符号表（相对 ro）
    return bytes(nro)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output')
    parser.add_argument('--bss', type=lambda v: int(v, 0), default=0x1000)
    parser.add_argument('--build-id', default='S2A-nro-synth')
    args = parser.parse_args()
    with open(args.output, 'wb') as out:
        out.write(build(args.bss, args.build_id.encode()))
