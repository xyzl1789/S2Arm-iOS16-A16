#!/usr/bin/env python3
"""常见机型表 pack/pso_default_pairs.tsv 的生成：一台设备都没见过（纯侧载导出、Windows 出包）时随包管线按它出（pack/jobs/ipa.py default_pairs，12-02 维护者定）。
输入：近 30 天玩家诊断按「GPU 架构 \\t 系统大版本 \\t 局数」统计的计数（维护方从诊断汇总出，诊断原文不进仓库）。
规则：归档只出一个系统大版本 --os（一个文件同一架构只装一个大版本）；能用这个归档的局 = 系统大版本 ≥ --os 且 ≤ --max-os 的那些
（--max-os：设备系统比归档目标新多少还能命中，按真机证过的写）；按局数从多到少取架构，直到累计覆盖全部局的 --cover（缺省 0.8）。
用法：pso_default_pairs.py --reports <诊断报告根> [--days 30] --pick 27:10 --pick 26:4 > pack/pso_default_pairs.tsv   （发版前跑一次，12-02 维护者：机型分布会变）
      pso_default_pairs.py <计数.tsv> --pick …   （计数已另算好时）
  --reports：诊断报告根（<根>/D-*/logs/*.txt），按文件修改时间取近 --days 天；每局读机型号（iPhone / iPad）→ 本文件旁 pack/gpu_models.tsv 的架构、「机器：系统 N.」的大版本
  --pick <大版本>:<个数>：这个大版本按局数取前几个架构（只算正好是这个大版本的局：iOS 27 设备不认 26 目标的归档，测试 iPhone 实测，12-02），
  可给几次，各大版本分目录随包（pipelines.ios<大版本>/）。也可用 --os / --max-os / --cover 按覆盖比例取单个大版本
"""
import argparse
import collections
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'pack/jobs'))
from archs import target_table   # noqa: E402  目标表里这个大版本出不了的架构（如 iOS 26 没有 A20 的 g19p）不收

CHIP = {'applegpu_g13p': 'A14', 'applegpu_g14p': 'A15', 'applegpu_g15p': 'A16', 'applegpu_g16p': 'A17 Pro', 'applegpu_g17p': 'A18',
        'applegpu_g18p': 'A19', 'applegpu_g19p': 'A20', 'applegpu_g13g': 'M1', 'applegpu_g14g': 'M2', 'applegpu_g15g': 'M3',
        'applegpu_g16g': 'M4', 'applegpu_g17g': 'M5'}


def pick(counts, osv, max_os, cover, table=None):
    """counts: {(架构, 大版本): 局数} → [(架构, 这个架构能用的局数)]，按局数从多到少，累计到 cover 为止；凑不够就全给。
    只收目标表里 iOS osv 出得了的架构"""
    total = sum(counts.values())
    table = target_table() if table is None else table
    usable = collections.Counter()
    for (a, v), n in counts.items():
        if osv <= v <= max_os and table.get(('ios', osv, a), (0, '缺'))[1] == '':
            usable[a] += n
    out, got = [], 0
    for a, n in usable.most_common():
        if total and got / total >= cover:
            break
        out.append((a, n)); got += n
    return out, got, total


def scan(root, days):
    """诊断报告 → {(架构, 大版本): 局数}。只读机型号与系统大版本两项，不留别的"""
    import glob, os, re, time
    tab = dict(l.split('\t') for l in (Path(__file__).resolve().parents[1] / 'pack/gpu_models.tsv').read_text(encoding='utf-8').splitlines() if l and not l.startswith('#'))
    pt_re, os_re = re.compile(rb'\b((?:iPhone|iPad)\d+,\d+)'), re.compile('机器：系统 (\\d+)\\.'.encode())
    now, out = time.time(), collections.Counter()
    for f in glob.glob(os.path.join(root, 'D-*', 'logs', '*.txt')):
        try:
            if now - os.path.getmtime(f) > days * 86400 or os.path.getsize(f) < 20000:
                continue
            b = open(f, 'rb').read(1 << 20)
        except OSError:
            continue
        p, o = pt_re.search(b), os_re.search(b)
        a = tab.get(re.sub(rb'-[A-Z]$', b'', p.group(1)).decode()) if p and o else None
        if a:
            out[(a, int(o.group(1)))] += 1
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('counts', nargs='?'); ap.add_argument('--reports'); ap.add_argument('--days', type=int, default=30); ap.add_argument('--os', type=int); ap.add_argument('--max-os', type=int)
    ap.add_argument('--cover', type=float, default=0.8); ap.add_argument('--pick', action='append', default=[])
    a = ap.parse_args()
    if bool(a.counts) == bool(a.reports):
        ap.error('计数文件与 --reports 二选一')
    counts = scan(a.reports, a.days) if a.reports else collections.Counter()
    for line in (open(a.counts, encoding='utf-8') if a.counts else []):
        f = line.rstrip('\n').split('\t')
        if len(f) == 3 and f[1].isdigit() and f[2].isdigit():
            counts[(f[0], int(f[1]))] += int(f[2])
    if a.pick:
        out, got, total = [], 0, sum(counts.values())
        for spec in a.pick:
            v, n = (int(x) for x in spec.split(':'))
            rows, _, _ = pick(counts, v, v, 1.0)
            out += [(arch, v, k) for arch, k in rows[:n]]; got += sum(k for _, k in rows[:n])
        print(f'# 常见机型表（pack/jobs/ipa.py default_pairs）：tools/pso_default_pairs.py {" ".join("--pick " + x for x in a.pick)} 由近 30 天玩家诊断计数生成，'
              f'每对只给正好这个系统大版本的设备用，覆盖 {got}/{total} 局（{100 * got / total:.0f}%）')
        print('# 列：GPU 架构\t系统大版本\t芯片\t能用的局占比')
        for arch, v, k in out:
            print(f'{arch}\t{v}\t{CHIP.get(arch, arch)}\t{100 * k / total:.1f}%')
        return 0
    rows, got, total = pick(counts, a.os, a.max_os, a.cover)
    print(f'# 常见机型表（pack/jobs/ipa.py default_pairs）：tools/pso_default_pairs.py 由近 30 天玩家诊断计数生成，iOS {a.os} 目标、系统 {a.os}–{a.max_os} 可用，'
          f'覆盖 {got}/{total} 局（{100 * got / total:.0f}%）')
    print('# 列：GPU 架构\t系统大版本\t芯片\t能用的局占比')
    for arch, n in rows:
        print(f'{arch}\t{a.os}\t{CHIP.get(arch, arch)}\t{100 * n / total:.1f}%')
    return 0 if total and got / total >= a.cover else 1


if __name__ == '__main__':
    sys.exit(main())
