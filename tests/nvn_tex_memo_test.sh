#!/usr/bin/env bash
# 门禁覆盖：graphics/nvn/gfx/nvn/nvn_tex.c graphics/nvn/gfx/nvn/nvn_tex.h graphics/nvn/gfx/nvn/nvn_fmt_info.h graphics/nvn/tests/t_nvn_tex_memo.c tests/nvn_tex_memo_test.sh
# 贴图排布记忆（nvn_tex.c lay_get / level_at，#2303 提交路径热点 ⑤）：记忆给出的排布、各级偏移 / GOB 列数 / 块高深与现算逐字段相同，键覆盖描述全部字段。
#   正版 -Werror + ASan/UBSan 跑 t_nvn_tex_memo 必须全过；四个负对照（键漏 pkg_layout / 各级少走一级 / 写回漏 layer_size / 排布写进组里第 0 路、键记在别的路）各自必须红，红行打出来。
#   纯 C，不开窗口、不碰 GPU。
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"; tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT; cd "$repo"
python3 - "$repo" "$tmp" <<'PY'
import os, subprocess, sys
repo, D = sys.argv[1:]; os.chdir(repo); cc = os.environ.get('CC', 'cc')
SRC = 'graphics/nvn/gfx/nvn/nvn_tex.c'; T = 'graphics/nvn/tests/t_nvn_tex_memo.c'
def die(s): print('【红】' + s); sys.exit(1)
def build(tag, inc_first=None, san=True):
    exe = os.path.join(D, tag)
    F = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror']
    if san: F += ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']
    inc = ([f'-I{inc_first}'] if inc_first else []) + ['-Igraphics/nvn/gfx/nvn']
    r = subprocess.run([cc, *F, *inc, '-o', exe, T], capture_output=True, text=True)
    if r.returncode: die(f'{tag} 编不过：' + r.stderr.strip()[:600])
    return exe
def run(exe):
    r = subprocess.run([exe], capture_output=True, text=True, errors='replace', timeout=300)
    return r.returncode, r.stdout + r.stderr
rc, out = run(build('pos'))
print(out.rstrip())
if rc or '✓ t_nvn_tex_memo：全过' not in out: die(f'正版 t_nvn_tex_memo 没过（rc={rc}）')
src = open(SRC, encoding='utf-8').read()
print('【负对照开始】', flush=True)
NEG = [
    ('键漏 pkg_layout', 'return !memcmp(a, b, sizeof *a);', 'return !memcmp(a, b, sizeof *a - sizeof(int));'),
    ('各级少走一级', 'level_walk(d, n - 1, dpl, w, h, z, L->tileH, L->tileD, t, 0, v->off, v->gobs);', 'level_walk(d, n - 2, dpl, w, h, z, L->tileH, L->tileD, t, 0, v->off, v->gobs);'),
    ('写回漏 layer_size', 'o->size = L->size; o->layer_size = L->layer_size;', 'o->size = L->size;'),
    ('排布写错路', '    e->d = *d; layout_calc(d, &e->L);', '    e->d = *d; layout_calc(d, &s->e[0].L);'),
]
for name, a, b in NEG:
    if src.count(a) != 1: die(f'负对照「{name}」的原文在 {SRC} 里找到 {src.count(a)} 处（应 1）：源码改了要同笔改这里')
    nd = os.path.join(D, 'neg_' + str(NEG.index((name, a, b))))
    os.makedirs(nd)
    open(os.path.join(nd, 'nvn_tex.c'), 'w', encoding='utf-8').write(src.replace(a, b))
    rc, out = run(build(os.path.basename(nd) + '_bin', nd))
    reds = [l for l in out.splitlines() if l.startswith('✗') or 'runtime error' in l or 'ERROR: AddressSanitizer' in l]
    if rc == 0 or not reds: die(f'负对照「{name}」没红（rc={rc}）：单测抓不出这种错')
    print(f'负对照「{name}」红（rc={rc}）：{reds[0][:200]}')
print('【负对照结束】', flush=True)
print('nvn_tex_memo_test：✓ 正版全过，4 个负对照全红')
PY
