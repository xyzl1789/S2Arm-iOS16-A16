#!/usr/bin/env python3
"""对照局起点声明与核对（docs/对照局模板.md「起点」；苹果 tools/ab_fixed.sh、iPhone 作业、安卓对照局模板共用这一份）。
跨局对照的前提是每局从同一个起点起：游戏自己的自动存档会改写存档槽，起点不核就会「同一起点」名不副实（一批安卓对照局起点全不一样、结论作废）。

起点哈希统一按「逐文件清单」算：每个文件一行「<内容 sha256>  <相对路径>」（同 sha256sum 输出），按相对路径排序后整份清单再算 sha256。
  本机目录由本工具自己算清单；起点在设备上（安卓 adb run-as、iPhone 经设备通道）时由调用方在设备上算好清单交进来（--manifest），平台差异留在调用方。
  清单另存 <局目录>/origin.manifest，对不上时能看出是哪些文件变了。

  ab_origin.py declare <局目录> <类型> [<起点目录>] [--manifest <清单文件>]
      起局前写 <局目录>/origin.json：类型 snapshot（即时存档快照目录）/ save_seed（存档起点）/ cold（冷启动、不带存档）、起点名、清单 sha256、文件数。
      该有起点的类型既没给起点目录也没给清单、起点不在、是空的、清单读不出、类型不认 → 退出 2（拒跑）。
  ab_origin.py verify <局目录> [--ref <基准局目录>] [--manifest <现算清单>]
      收局后核，写回 origin.json 的 verdict：
        ① 起点没被改写：本机目录起点现算清单、设备起点用调用方交来的现算清单（按清单声明的必须给），与起局前逐行相同；
        ② snapshot：恢复后第 1 秒截图（b_after_01s.png，runtime/src/snapshot.c 存）在，给了 --ref 时与基准局同一张图相关 ≥ 0.98（比法同 ab_fixed_snapcmp）；
        ③ save_seed、本机种子目录：host.log 的「S2A 带存档起局：account ← …/account（N 个文件，M 字节）」与种子 account/ 的文件数、字节数相同（灌入的就是这份；
           iPhone 上路径是推过去的副本）；按清单声明的（设备上直接恢复的存档）不查这一行，以清单为证；
        ④ cold：host.log 里「带存档起局」0 行。
      退出码 0 = 这局计入；1 = 不计入（原因在 verdict 与末行）；2 = 没有 origin.json（没声明起点的局一律不计入）。
  ab_origin.py head <局目录>…   每局一行「起点：类型 名 哈希前 12 位 · 计入 / 不计入（原因）」，放报告头"""
import hashlib
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ab_fixed_snapcmp import corr, luma   # noqa: E402  比图同一份口径

KINDS = ('snapshot', 'save_seed', 'cold')
MIN_CORR = 0.98   # 同一快照恢复后第 1 秒：一款按真实时间推进的游戏 6 局真局两两相关 1.0；不同起点的真截图在 0 以下
LINE = re.compile(r'^([0-9a-fA-F]{64}) [ *](?:\./)?(.+)$')


def dir_manifest(root):
    """本机目录 → 清单行（「sha256  相对路径」）"""
    rows = []
    for dp, dirs, files in os.walk(root):
        for f in files:
            p = os.path.join(dp, f); fh = hashlib.sha256()
            with open(p, 'rb') as fp:
                for chunk in iter(lambda: fp.read(1 << 22), b''):
                    fh.update(chunk)
            rows.append((os.path.relpath(p, root).replace(os.sep, '/'), fh.hexdigest()))
    return norm(rows)


def read_manifest(path):
    """调用方交来的清单文件 → 清单行；有看不懂的行 → None（不猜）"""
    rows = []
    try:
        for l in open(path, encoding='utf-8', errors='replace'):
            l = l.rstrip('\n')
            if not l.strip():
                continue
            m = LINE.match(l)
            if not m:
                return None
            rows.append((m.group(2), m.group(1).lower()))
    except OSError:
        return None
    return norm(rows)


def norm(rows):
    """按相对路径（字节序）排序、同一格式：两边各自怎么排、前缀带不带 ./ 都不影响哈希"""
    return [f'{h}  {p}' for p, h in sorted(rows, key=lambda r: r[0].encode())]


def man_sha(lines):
    return hashlib.sha256(''.join(l + '\n' for l in lines).encode()).hexdigest()


def opt(argv, name):
    if name in argv:
        i = argv.index(name)
        if i + 1 < len(argv):
            v = argv[i + 1]; del argv[i:i + 2]; return v
    return None


def declare(run, kind, src, manifest):
    if kind not in KINDS:
        print(f'🔴 起点类型只认 {" / ".join(KINDS)}（给了 {kind!r}），拒跑'); return 2
    rec = dict(kind=kind, name='', path='', sha256='', files=0, by='')
    lines = None
    if kind != 'cold':
        if manifest:
            lines = read_manifest(manifest)
            if lines is None:
                print(f'🔴 清单 {manifest} 读不出或有看不懂的行，拒跑'); return 2
            rec['by'] = 'manifest'
        elif src and os.path.isdir(src):
            lines = dir_manifest(src); rec['by'] = 'dir'
        else:
            print(f'🔴 {kind} 起点不在（{src or "没给起点目录也没给清单"}），拒跑'); return 2
        if not lines:
            print(f'🔴 {kind} 起点是空的（{src or manifest}），拒跑'); return 2
        rec.update(name=os.path.basename(os.path.normpath(src or os.path.dirname(os.path.abspath(manifest)))),
                   path=os.path.abspath(src) if src else '', sha256=man_sha(lines), files=len(lines))
    os.makedirs(run, exist_ok=True)
    if lines:
        open(os.path.join(run, 'origin.manifest'), 'w').write(''.join(l + '\n' for l in lines))
    json.dump(rec, open(os.path.join(run, 'origin.json'), 'w'), ensure_ascii=False, indent=1)
    print(f'起点：{kind} {rec["name"] or "-"} {rec["sha256"][:12] or "-"}（{rec["files"]} 个文件）'); return 0


def host_log(run):
    try:
        return open(os.path.join(run, 'host.log'), encoding='utf-8', errors='replace').read()
    except OSError:
        return None


def diff_hint(old, new):
    a, b = set(old), set(new)
    gone, add = sorted(a - b), sorted(b - a)
    return f'少 / 变 {len(gone)} 行、多 / 变 {len(add)} 行' + (f'，例：{(gone or add)[0].split("  ", 1)[1][:60]}' if gone or add else '')


def verify(run, ref=None, manifest=None):
    p = os.path.join(run, 'origin.json')
    if not os.path.isfile(p):
        print(f'🔴 {run} 没有起点声明（origin.json），不计入'); return 2
    rec = json.load(open(p)); why = []
    if rec['kind'] != 'cold':
        old = open(os.path.join(run, 'origin.manifest')).read().splitlines() if os.path.isfile(os.path.join(run, 'origin.manifest')) else []
        if rec.get('by') == 'manifest':
            now = read_manifest(manifest) if manifest else None
            if now is None:
                why.append('按清单声明的起点，收局没交现算清单（或读不出），核不了')
        else:
            now = dir_manifest(rec['path']) if os.path.isdir(rec['path']) else None
            if now is None:
                why.append('起点目录收局时不在了')
        if now is not None and man_sha(now) != rec['sha256']:
            why.append(f'起点在局里被改写（起局前 {rec["sha256"][:12]}、收局后 {man_sha(now)[:12]}；{diff_hint(old, now)}）')
    log = host_log(run)
    if rec['kind'] == 'cold':
        if log is None:
            why.append('没有 host.log')
        elif log.count('带存档起局'):
            why.append(f'冷启动局却带了存档（「带存档起局」{log.count("带存档起局")} 行）')
    elif rec['kind'] == 'save_seed' and rec.get('by') != 'manifest':
        # 服务层灌存档那行记的是它读的路径（iPhone 上是推到 Documents 下的副本），所以按这一行自带的文件数 / 字节数与本机种子的 account/ 比
        acc = os.path.join(rec['path'], 'account'); n = b = 0
        for dp, _, fs in os.walk(acc):
            for f in fs:
                n += 1; b += os.path.getsize(os.path.join(dp, f))
        got = re.findall(r'S2A 带存档起局：account ← .*?/account（(\d+) 个文件，(\d+) 字节）', log or '')
        if (str(n), str(b)) not in got:
            why.append(f'host.log 里灌入的存档不是这份种子（种子 account/ {n} 个文件 {b} 字节；日志 {"、".join(f"{x} 个 {y} 字节" for x, y in got) or "没有灌存档行"}）')
    elif rec['kind'] == 'snapshot':
        shot = os.path.join(run, 'b_after_01s.png')
        if not os.path.isfile(shot):
            why.append('没有恢复后第 1 秒截图 b_after_01s.png（快照没恢复成？）')
        elif ref and os.path.abspath(ref) != os.path.abspath(run):
            base = os.path.join(ref, 'b_after_01s.png')
            if not os.path.isfile(base):
                why.append(f'基准局 {ref} 没有 b_after_01s.png，比不了')
            else:
                c = corr(luma(shot), luma(base))
                rec['corr_ref'] = round(c, 4)
                if c < MIN_CORR:
                    why.append(f'恢复后第 1 秒画面与基准局不一致（相关 {c:.3f} < {MIN_CORR}）')
    rec['verdict'] = '不计入：' + '；'.join(why) if why else '计入'
    json.dump(rec, open(p, 'w'), ensure_ascii=False, indent=1)
    print(f'{run}：{rec["verdict"]}'); return 1 if why else 0


def head(runs):
    for r in runs:
        try:
            rec = json.load(open(os.path.join(r, 'origin.json')))
            print(f'起点：{rec["kind"]} {rec["name"] or "-"} {rec["sha256"][:12] or "-"} · {rec.get("verdict", "未核")}  {r}')
        except (OSError, ValueError):
            print(f'起点：没有声明 · 不计入  {r}')
    return 0


def main(argv):
    argv = list(argv); man = opt(argv, '--manifest'); ref = opt(argv, '--ref')
    if argv[:1] == ['declare'] and len(argv) in (3, 4):
        return declare(argv[1], argv[2], argv[3] if len(argv) == 4 else '', man)
    if argv[:1] == ['verify'] and len(argv) == 2:
        return verify(argv[1], ref, man)
    if argv[:1] == ['head'] and len(argv) >= 2:
        return head(argv[1:])
    print(__doc__); return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
