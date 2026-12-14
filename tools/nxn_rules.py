#!/usr/bin/env python3
"""nxnative 单款档案的 MATCH_CUTS → 我方指纹规则 runtime/fix/match/<程序号>.tsv（pack/fn_match.py 规则格式，指纹写 nxn:<sha256>）。

nxnative（seedds/nxnative，MIT License，Copyright (c) 2026 seedds）的 dm/games/<程序号>/patches.py 用自己的函数指纹登记跨版本改字（MATCH_CUTS）。
静态读（ast，不执行对方代码）：只认字面量、文件里先赋值的字符串常量、字符串相加；别的写法这一款不收、打一行。
每条规则成一组（多函数规则的函数同组，全有全无），组里写 source nxnative <提交>：维护者 11-29 定，社区来的缺陷修补在
「指纹唯一命中 + 原字逐字全对 + 一组全有全无」时就打、标「社区实测」（我方自己的规则仍按 checked）。
不收：called_by 规则（我方 fn_match 不支持）、缩小地址空间预留的（通用层）、绕开账号 / 会员 / 购买 / 授权验证的（用途标 account / entitlement / license 一类，
或说明命中 tools/patch_index.py NXN_AUTH；程序号钉住的 NXN_EXCLUDE）——只让游戏别死等我们不提供的联机服务（大厅、匹配、排行榜）、离线照常能玩的算兼容修复，可以收、
按对方 BINDING 标的用途只收缺陷修补（runtime / race）：frame rate（60 帧走社区补丁库与 60 帧开关）、rendering、address space / memory（通用层）不进缺省就打的修补表；没标用途的不收。

用法：nxn_rules.py <nxnative 检出> <输出目录 runtime/fix/match> [--only <程序号>,…] [--dry]
  每款写一份 <程序号>.tsv（同输入同输出）；--dry 只打印收 / 不收清单。"""
import ast
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import patch_index as P   # noqa: E402  分类口径同社区补丁库

TID = re.compile(r'^0[14][0-9A-Fa-f]{14}$')


class Unsupported(ValueError):
    pass


def static_eval(node, env):
    """字面量 / 先赋值的字符串常量 / 字符串相加；别的 → Unsupported"""
    if isinstance(node, ast.Constant): return node.value
    if isinstance(node, ast.Name):
        if node.id in env: return env[node.id]
        raise Unsupported(f'名字 {node.id} 不是先赋值的字符串常量')
    if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Add):
        a, b = static_eval(node.left, env), static_eval(node.right, env)
        if isinstance(a, str) and isinstance(b, str): return a + b
        raise Unsupported('只认字符串相加')
    if isinstance(node, (ast.List, ast.Tuple)): return [static_eval(e, env) for e in node.elts]
    if isinstance(node, ast.Dict):
        if any(k is None for k in node.keys): raise Unsupported('不认 ** 展开')
        return {static_eval(k, env): static_eval(v, env) for k, v in zip(node.keys, node.values)}
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub) and isinstance(node.operand, ast.Constant): return -node.operand.value
    raise Unsupported(f'不认的写法 {type(node).__name__}')


FIX_PURPOSES = {'runtime', 'race'}   # 对方 BINDING 的用途：只收修复类；frame rate / rendering 走别的路，address space / memory 归通用层
# 界线（维护者 11-29）：绕开账号、会员、购买或授权验证的一律不收（用途标这一类的、或说明命中 patch_index.NXN_AUTH 的）；
#   只是让游戏别死等我们不提供的联机服务（大厅、匹配、排行榜回包）、离线单机照常能玩的，属兼容修复，可以收
GATE_PURPOSES = re.compile(r'account|auth|entitle|licen[cs]e|purchase|subscription|membership|ownership|drm', re.I)


def match_cuts(src):
    """patches.py 源码 → (MATCH_CUTS['main'] 规则列表, BINDING 列表)；没有 → []；写法不认 → Unsupported"""
    env, out, binding = {}, [], []
    for n in ast.parse(src).body:
        if isinstance(n, ast.Assign) and len(n.targets) == 1 and isinstance(n.targets[0], ast.Name):
            name = n.targets[0].id
            if name == 'MATCH_CUTS':
                d = static_eval(n.value, env)
                out = d.get('main', []) if isinstance(d, dict) else []
            elif name == 'BINDING':
                try:
                    binding = static_eval(n.value, env)
                except Unsupported:
                    binding = []
            else:
                try:
                    v = static_eval(n.value, env)
                    if isinstance(v, str): env[name] = v
                except Unsupported:
                    pass
    return out, binding


def words(old, new):
    """多字节改字 → [(相对字偏移, 原字, 新字)]，字是小端 32 位（同我方 c 行）"""
    ob, nb = bytes.fromhex(old), bytes.fromhex(new)
    if len(ob) != len(nb) or len(ob) % 4: raise Unsupported('原 / 新字节长度不等或不是整字')
    return [(k, ob[k:k + 4][::-1].hex(), nb[k:k + 4][::-1].hex()) for k in range(0, len(ob), 4)]


def text_of(r):
    return ' '.join([r.get('name', '')] + [c[3] if len(c) > 3 else '' for f in r.get('functions', [r]) for c in f.get('cuts', [])])


def purpose_of(name, binding):
    """对方 BINDING 里这条规则的用途（what 与规则名相同或是它的开头）；没标 → None"""
    for b in binding if isinstance(binding, list) else []:
        w = b.get('what', '') if isinstance(b, dict) else ''
        if w and (name == w or name.startswith(w)): return b.get('purpose')
    return None


def convert(tid, rules, commit, binding=()):
    """→ (规则文本 | None, [(规则名, 不收原因)])。按对方 BINDING 标的用途收：只收 runtime / race（缺陷修补）；没标用途的不收（不猜）"""
    body, skipped = [], []
    for k, r in enumerate(rules, 1):
        name = r.get('name', f'#{k}')
        if 'called_by' in r: skipped.append((name, 'called_by 规则（我方 fn_match 不支持）')); continue
        t, pur = text_of(r), purpose_of(name, binding)
        why = ('绕开账号 / 会员 / 购买 / 授权验证' if P.NXN_AUTH.search(t) or (pur and GATE_PURPOSES.search(pur)) else '缩小地址空间预留（通用层）' if P.NXN_ADDR.search(t)
               else '对方没标用途' if pur is None else f'用途 {pur}（只收修复类 runtime / race）' if pur not in FIX_PURPOSES else '')
        if why: skipped.append((name, why)); continue
        try:
            fns = r.get('functions') or [dict(size=r['size'], fingerprints=r['fingerprints'], cuts=r['cuts'])]
            g = [f'group nxn{k}   # {name[:150]}', f'source nxnative {commit[:12]}']
            for j, f in enumerate(fns, 1):
                prints = ' '.join(f'nxn:{fp}' for fp in f['fingerprints'])
                g.append(f'match f{j} main {f["size"]:x} {prints}')
                for c in f['cuts']:
                    for d, o, w in words(c[1], c[2]):
                        g.append(f'c\tmain\t+{c[0] + d:x}\tword\t{o}\t{w}\t# {" ".join(str(c[3] if len(c) > 3 else "").split())[:160]}')
            body += g + ['end']
        except (Unsupported, KeyError, TypeError, ValueError) as e:
            skipped.append((name, f'规则形状不认：{e}'))
    if not body: return None, skipped
    head = [f'# 由 tools/nxn_rules.py 从 nxnative（seedds/nxnative，MIT）{commit[:12]} dm/games/{tid}/patches.py MATCH_CUTS 生成，勿手改；',
            '# 社区实测，我方未验：指纹唯一命中、原字逐字全对、一组全有全无才打（pack/fn_match.py source）。']
    return '\n'.join(head + body) + '\n', skipped


def main(argv):
    if len(argv) < 2: print(__doc__); return 2
    src, out = argv[0], argv[1]; dry = '--dry' in argv
    only = set(argv[argv.index('--only') + 1].upper().split(',')) if '--only' in argv else None
    commit = subprocess.run(['git', '-C', src, 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip() or 'unknown'
    games = os.path.join(src, 'dm', 'games'); wrote = 0
    for tid in sorted(os.listdir(games)):
        p = os.path.join(games, tid, 'patches.py')
        if not TID.match(tid) or not os.path.isfile(p) or (only and tid.upper() not in only): continue
        if tid.upper() in P.NXN_EXCLUDE: print(f'{tid}：不引入（{P.NXN_EXCLUDE[tid.upper()]}）'); continue
        try:
            rules, binding = match_cuts(open(p, encoding='utf-8', errors='replace').read())
        except (Unsupported, SyntaxError) as e:
            print(f'{tid}：MATCH_CUTS 读不了（{e}），不收'); continue
        if not rules: continue
        text, skipped = convert(tid.upper(), rules, commit, binding)
        for n, why in skipped: print(f'{tid}：不收「{n[:60]}」：{why}')
        if text:
            print(f'{tid}：收 {text.count(chr(10) + "group ")} 组 → {out}/{tid.upper()}.tsv')
            if not dry:
                os.makedirs(out, exist_ok=True); open(os.path.join(out, f'{tid.upper()}.tsv'), 'w').write(text); wrote += 1
    print(f'写了 {wrote} 份')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
