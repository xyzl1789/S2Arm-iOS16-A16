#!/usr/bin/env python3
"""按 nxnative 的函数指纹定位函数（pack/fn_match.py 的第二种指纹：规则里写 nxn:<sha256>）。

nxnative（seedds/nxnative，MIT License，Copyright (c) 2026 seedds）的单款档案用自己的函数指纹登记跨版本补丁（MATCH_CUTS）。
我们直接认它记录的指纹，不必手上有每一版原件：算法逐字照它的 dm/tools/nso_match.py（Image._body / _callee / fingerprint），
函数边界、导入表用我方 fn_match.Image 已有的（同样来自 main 自带的 eh_frame 与 DT_JMPREL）。验收：在我方解压的主程序上复算出它记录的指纹。

与我方 fn_match 自己的指纹的不同处（都照对方）：ADRP 之后低 12 位的配对只认 64 位 add 立即数与 load / store 立即数，
遇到跳转 / br / blr / ret 或目的寄存器被写（按 capstone 的寄存器写入分析）就停；指纹 = sha256(JSON [函数体摘要, [[偏移, 被调者], …]])，
被调者先认导入名、再认 svc 包装（不在函数表里时）、再认有边界的函数（["function", 大小, 函数体摘要]）。
要 capstone（Mac 启动器随包 5.0.7）；没有 capstone → 这类规则在本机算不了，按「本版不适用」处理，不猜。"""
import hashlib
import json
import struct

TRAP_WORD, BRK = 0xe7ffdefe, 0xd4200000   # 不返回的调用后编译器留的字，capstone 解不了，按 brk 解；摘要仍按原字算


class NxnUnavailable(RuntimeError):
    pass


def _signed(n, bits):
    return n - (1 << bits) if n & (1 << (bits - 1)) else n


def _relative(w):
    if w & 0x7c000000 == 0x14000000: return 0x03ffffff, _signed(w & 0x3ffffff, 26) * 4
    if w & 0xff000010 == 0x54000000 or w & 0x7e000000 == 0x34000000:
        return 0x00ffffe0, _signed((w >> 5) & 0x7ffff, 19) * 4
    if w & 0x7e000000 == 0x36000000: return 0x0007ffe0, _signed((w >> 5) & 0x3fff, 14) * 4
    return None


class NxnPrints:
    """在 fn_match.Image（函数表 start → 大小、映像、导入槽）上按 nxnative 口径算指纹"""

    def __init__(self, image):
        try:
            from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
        except ImportError as e:
            raise NxnUnavailable('没有 capstone，算不了 nxnative 指纹') from e
        self.im = image
        self.md = Cs(CS_ARCH_ARM64, CS_MODE_ARM); self.md.detail = True
        self._bodies, self._fps = {}, {}

    def body(self, start):
        if start in self._bodies: return self._bodies[start]
        end = start + self.im.functions[start]
        code = self.im.img[start:end]
        words = list(struct.unpack('<' + 'I' * (len(code) // 4), code))
        decode = struct.pack('<' + 'I' * len(words), *(BRK if w == TRAP_WORD else w for w in words))
        ins = list(self.md.disasm(decode, start))
        if len(ins) * 4 != len(code): raise ValueError(f'函数 {start:#x} 解不开')
        normalized, branches = words.copy(), []
        for i, (w, op) in enumerate(zip(words, ins)):
            branch = _relative(w)
            if branch:
                mask, delta = branch; target = op.address + delta
                if not start <= target < end:
                    normalized[i] &= ~mask
                    branches.append((i * 4, target))
            elif w & 0x1f000000 == 0x10000000:   # adr / adrp
                delta = _signed(((w >> 29) & 3) | ((w >> 5) & 0x7ffff) << 2, 21)
                if w & 0x80000000 or not start <= op.address + delta < end:
                    normalized[i] &= 0x9f00001f
            elif w & 0x3b000000 == 0x18000000:   # 字面量 ldr
                target = op.address + _signed((w >> 5) & 0x7ffff, 19) * 4
                if not start <= target < end: normalized[i] &= 0xff00001f
            if w & 0x9f000000 != 0x90000000: continue
            rd = w & 31
            for j in range(i + 1, min(i + 9, len(words))):
                u = words[j]
                if ((u & 0xffc00000 == 0x91000000 or u & 0x3b000000 == 0x39000000) and (u >> 5) & 31 == rd):
                    normalized[j] &= ~0x3ffc00
                    break
                if _relative(u) or ins[j].mnemonic in ('br', 'blr', 'ret'): break
                _, writes = ins[j].regs_access()
                if any(ins[j].reg_name(r) in (f'x{rd}', f'w{rd}', {29: 'fp', 30: 'lr'}.get(rd, '')) for r in writes): break
        digest = hashlib.sha256(struct.pack('<' + 'I' * len(normalized), *[x & 0xffffffff for x in normalized])).hexdigest()
        self._bodies[start] = digest, branches
        return digest, branches

    def _plt_import(self, target):
        im = self.im
        if 0 <= target <= im.text_end - 16:
            a, b, c, d = struct.unpack_from('<4I', im.img, target)
            if (a & 0x9f00001f == 0x90000010 and b & 0xffc003ff == 0xf9400211
                    and c & 0xffc003ff == 0x91000210 and d == 0xd61f0220):
                page = (target & ~0xfff) + (_signed(((a >> 29) & 3) | ((a >> 5) & 0x7ffff) << 2, 21) << 12)
                lo = ((b >> 10) & 0xfff) * 8
                if (c >> 10) & 0xfff == lo: return im._import_slots().get(page + lo)
        return None

    def _callee(self, target):
        im = self.im
        if 0 <= target <= im.text_end - 16:
            a, b = struct.unpack_from('<2I', im.img, target)
            name = self._plt_import(target)
            if name: return ['import', name]
            if a & 0xffe0001f == 0xd4000001 and b == 0xd65f03c0 and target not in im.functions: return ['svc', (a >> 5) & 0xffff]
        if target not in im.functions: raise ValueError(f'被调者 {target:#x} 没有边界也不是导入')
        return ['function', im.functions[target], self.body(target)[0]]

    def fingerprint(self, start):
        if start not in self._fps:
            body, branches = self.body(start)
            refs = [[off, self._callee(t)] for off, t in branches]
            self._fps[start] = hashlib.sha256(json.dumps([body, refs], separators=(',', ':')).encode()).hexdigest()
        return self._fps[start]

    def find(self, size, prints):
        out = []
        for s, n in self.im.functions.items():
            if n != size: continue
            try:
                if self.fingerprint(s) in prints: out.append(s)
            except ValueError:
                pass
        return sorted(out)
