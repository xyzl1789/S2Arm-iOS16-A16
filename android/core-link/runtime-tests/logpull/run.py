#!/usr/bin/env python3
"""游戏进程宿主日志直取口单测（android/native/logpull.c）：只能 Linux（抽象套接字、SO_PEERCRED）。
正例 6 项 + 两个变异负对照（去掉对端身份检查 / 忽略请求偏移），变异必须红在对应断言。
用法：python3 android/core-link/runtime-tests/logpull/run.py --out <仓库外新目录>"""
import argparse, pathlib, platform, signal, subprocess, sys
ROOT = pathlib.Path(__file__).resolve().parents[4]
ap = argparse.ArgumentParser(); ap.add_argument('--out', type=pathlib.Path, required=True); ap.add_argument('--cc', default='cc'); a = ap.parse_args()
if platform.system() != 'Linux': sys.exit('logpull_test：只能 Linux（抽象套接字、SO_PEERCRED）')
out = a.out.resolve(); out.mkdir(parents=True, exist_ok=True)
test = ROOT/'android/core-link/runtime-tests/logpull/logpull_test.c'
flags = [a.cc, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-pthread', '-DS2A_UNIT_TEST', '-I', str(ROOT/'runtime/src'), '-I', str(ROOT/'runtime/include')]
def build(src, exe, extra=()):
    subprocess.run(flags + list(extra) + [str(src), '-o', str(exe)], check=True)
exe = out/'logpull_test'; build(test, exe)
r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30); print(r.stdout, end='')
def why(p):
    rc = f'被信号 {signal.Signals(-p.returncode).name} 杀掉' if p.returncode < 0 else f'退出码 {p.returncode}'
    return f'{rc}；stderr：\n{p.stderr}' if p.stderr else rc
if r.returncode: sys.exit(f'【红】logpull_test {why(r)}')
print('【负对照开始】', flush=True)
prod = (ROOT/'android/native/logpull.c').read_text()
mutants = [
    ('no-peer-check', 'cr.uid != s2a_logpull_peer_uid', '0', '对端身份不符'),
    ('ignore-offset', 'unsigned long long off = strtoull(line, &end, 10);', 'unsigned long long off = strtoull(line, &end, 10); off = 0;', '从偏移 6 拉回尾巴'),
]
for name, old, new, expect in mutants:
    assert prod.count(old) == 1, (name, 'mutation anchor')
    d = out/name; d.mkdir(exist_ok=True)
    (d/'logpull.c').write_text(prod.replace(old, new).replace('#include "../../runtime/src/native.h"', f'#include "{ROOT}/runtime/src/native.h"'))
    src = (d/'t.c'); src.write_text(test.read_text().replace('#include "../../../native/logpull.c"', f'#include "{d/"logpull.c"}"'))
    build(src, d/'t', ['-I', str(ROOT/'android/native')])
    m = subprocess.run([str(d/'t')], capture_output=True, text=True, timeout=30)
    if m.returncode == 0 or expect not in m.stdout: sys.exit(f'【红】负对照 {name} 没变红（期望红在「{expect}」；{why(m)}）：\n{m.stdout}')
    print(f'{name}：已拦住（红在「{expect}」）')
print('【负对照结束】')
print('PASS logpull：6 项正例 + 2 个变异负对照')
