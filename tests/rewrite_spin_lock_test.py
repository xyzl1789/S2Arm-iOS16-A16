#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""Check balanced lock polls, invariant stores, and exits that update state."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM

# 门禁覆盖：runtime/rewriter/*
md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
md.detail = True


def copied_shape(words, image, backedge):
    """Every exclusive sequence is copied intact, including its internal branches."""
    def ins(a):
        return next(md.disasm(image[a:a+4], a))
    def target(i):
        return i.operands[-1].imm
    trampoline = ins(backedge)
    assert trampoline.mnemonic == 'b'
    outer = ins(target(trampoline))
    assert outer.mnemonic == 'cbz'
    copied = target(outer)
    original = struct.pack('<%dI' % len(words), *words)
    for a in range(0x104, backedge, 4):
        before = next(md.disasm(original[a-0x100:a-0x100+4], a))
        after = ins(copied+a-0x104)
        assert before.mnemonic == after.mnemonic
        if before.mnemonic == 'b' or before.mnemonic in ('cbz','cbnz','b.ne'):
            assert target(after) == copied+target(before)-0x104
        else:
            assert before.bytes == after.bytes
    gated = ins(copied+backedge-0x104)
    assert gated.mnemonic == 'cbz'
    gate = target(gated)
    assert ins(gate).mnemonic == 'stp'
    for a in range(gate+4, gate+160, 4):
        if ins(a).mnemonic == 'b':
            assert target(ins(a)) == copied
            break
    else:
        raise AssertionError('gate has no return to copied loop')


def nso(words, dest):
    text = bytearray(0x1000)
    struct.pack_into('<II', text, 0, 0x14000040, 0x1000)
    struct.pack_into('<%dI' % len(words), text, 0x100, *words)
    ro = bytearray(0x1000)
    struct.pack_into('<4sIIIii', ro, 0, b'MOD0', 0, 0, 0, 0x100, 0x120)
    struct.pack_into('<BBBBiIii', ro, 0x100, 1, 0x1B, 0x03, 0x3B,
                     0x1200 - 0x1104, 1, 0x100 - 0x1100, 0x1218 - 0x1100)
    ro[0x200:0x218] = struct.pack('<II', 0x14, 0) + bytes([1]) + b'zR\0' + bytes([4, 0x78, 30, 1, 0x1B]) + bytes(7)
    struct.pack_into('<IIii', ro, 0x218, 0x10, 0x121C - 0x1200, 0x100 - 0x1220, len(words)*4)
    h = bytearray(0x100)
    h[:4] = b'NSO0'
    for i, segment in enumerate((text, ro, bytes(0x1000))):
        struct.pack_into('<III', h, 0x10+i*16, 0x100+i*0x1000, i*0x1000, len(segment))
        struct.pack_into('<I', h, 0x60+i*4, len(segment))
    h[0x40:0x50] = bytes(range(16))
    dest.write_bytes(h+text+ro+bytes(0x1000))


# Original synthetic instructions, independently checked against Apple clang.
# Keep fixtures runnable without a platform assembler; only branch labels vary.
FIXED = {
    'clrex': 0xd5033f5f,
    'cmp w10,#1': 0x7100055f,
    'cmp w8,#1': 0x7100051f,
    'ldaxr w8,[x0]': 0x885ffc08,
    'ldr w10,[x1]': 0xb940002a,
    'mov w12,#1': 0x5280002c,
    'ret': 0xd65f03c0,
    'stlr wzr,[x0]': 0x889ffc1f,
    'stlr wzr,[x2]': 0x889ffc5f,
    'stlr xzr,[x0]': 0xc89ffc1f,
    'stlxr w9,w12,[x0]': 0x8809fc0c,
    'stlxr w9,wzr,[x0]': 0x8809fc1f,
    'str w10,[x2]': 0xb900004a,
    'str w12,[x2,#4]': 0xb900044c,
    'str wzr,[x2]': 0xb900005f,
    'str wzr,[x3]': 0xb900007f,
    'str xzr,[x2]': 0xf900005f,
}


def assemble_fixture(text):
    labels, statements = {}, []
    for line in text.splitlines():
        line = line.strip()
        if ':' in line:
            label, line = line.split(':', 1)
            labels[label] = len(statements)
            line = line.strip()
        if line:
            statements.append(line)
    words = []
    for pc, line in enumerate(statements):
        if line in FIXED:
            word = FIXED[line]
        elif line.startswith('b '):
            off = labels[line[2:]]-pc
            word = 0x14000000 | (off & 0x3ffffff)
        elif line.startswith('b.ne '):
            off = labels[line[5:]]-pc
            word = 0x54000001 | ((off & 0x7ffff) << 5)
        else:
            op, args = line.split(' ', 1)
            assert op in ('cbz', 'cbnz'), line
            reg, label = (x.strip() for x in args.split(','))
            off = labels[label]-pc
            word = (0x34000000 if op == 'cbz' else 0x35000000) | ((off & 0x7ffff) << 5) | int(reg[1:])
        words.append(word)
    return words


def acquire(clrex):
    if clrex:
        return 'ldaxr w8,[x0]\ncbz w8, taken\nclrex\nb loop\ntaken: stlxr w9,w12,[x0]\ncbnz w9,loop'
    return 'ldaxr w8,[x0]\ncbnz w8,loop\nstlxr w9,w12,[x0]\ncbnz w9,loop'


def release(base='x0', clrex=False):
    if clrex:
        return f'clear: clrex\nrel: ldaxr w8,[{base}]\ncmp w8,#1\nb.ne clear\nstlxr w9,wzr,[{base}]\ncbnz w9,rel'
    return f'stlr wzr,[{base}]'


cases = [
    ('lock_clear', acquire(True), release(clrex=True), True),
    ('lock_store_release', acquire(True), release(), True),
    ('lock_no_clrex', acquire(False), release(), True),
    ('lock_clear_no_clrex', acquire(False),
     'rel: ldaxr w8,[x0]\ncmp w8,#1\nb.ne rel\nstlxr w9,wzr,[x0]\ncbnz w9,rel', True),
    ('nested_test_and_release_entry',
     acquire(True)+'\nready: ldr w10,[x1]\ncmp w10,#1\nb.ne ready',
     'b rel\n'+release(clrex=True), True),
    ('fixed_stores_before_lock',
     'str wzr,[x2]\nstr w12,[x2,#4]\nlock:\n'+acquire(True).replace('loop','lock'), release(), True),
    ('fixed_zero_store_before_lock',
     'str xzr,[x2]\nlock:\n'+acquire(False).replace('loop','lock'), release(), True),
    ('fixed_store_with_update_exit',
     'str wzr,[x3]\nlock:\n'+acquire(False).replace('loop','lock'),
     'cbnz w10,changed\n'+release()+'\nb tail\nchanged: str w10,[x2]\n'+release()+'\ntail:', True),
    ('held_across_backedge', acquire(True), '', False),
    ('different_unlock_word', acquire(True), release('x2'), False),
    ('different_unlock_width', acquire(True), 'stlr xzr,[x0]', False),
    ('release_without_acquire', '', release(), False),
    ('changing_stored_value', acquire(True), 'str w10,[x2]\n'+release(), False),
    ('too_many_fixed_stores',
     'str wzr,[x2]\n'*5+'lock:\n'+acquire(True).replace('loop','lock'), release(), False),
]
failures = 0
with tempfile.TemporaryDirectory(prefix='s2arm-lock-poll-') as tmp:
    tmp = Path(tmp)
    for name, acq, rel, expected in cases:
        words = assemble_fixture('mov w12,#1\nloop:\n'+acq+'\nldr w10,[x1]\n'+rel+'\ncbz w10,loop\nret\n')
        inp = tmp/(name+'.nso')
        nso(words, inp)
        out = tmp/name
        out.mkdir()
        run = subprocess.run([sys.argv[1],str(inp),str(out),'main'],
                             env=dict(os.environ,S2A_REWRITE_SPIN='1'),text=True,capture_output=True)
        if run.returncode:
            print('FAIL',name,'rewrite exit',run.returncode,run.stdout[-1000:],run.stderr[-500:])
            failures += 1
            continue
        regions = {int(line.split('\t')[0],16): {int(x,16) for x in line.split('\t')[2].split()}
                   for line in (out/'main.sites.tsv').read_text().splitlines() if '\tS\t' in line}
        outer_backedge = 0x100 + 4*(len(words)-2)
        actual = outer_backedge in regions.get(0x104, set())
        ok = actual == expected
        if ok and expected:
            try:
                image = (out/'main.patched.bin').read_bytes()
                if name == 'fixed_store_with_update_exit':
                    # The changing store ends a path; it stays in the original code.
                    code = struct.pack('<%dI' % len(words), *words)
                    changed = next(i for i in md.disasm(code,0x100)
                                   if i.mnemonic == 'str' and i.op_str.startswith('w10,'))
                    assert image[changed.address:changed.address+4] == changed.bytes
                else:
                    copied_shape(words, image, outer_backedge)
            except (AssertionError, StopIteration):
                ok = False
                print('FAIL',name,'copied exclusive sequence or gate branch')
        print('PASS' if ok else 'FAIL',name,'outer poll expected',expected,'actual',actual)
        failures += not ok
print('lock-poll cases',len(cases),'failed',failures)
sys.exit(bool(failures))
