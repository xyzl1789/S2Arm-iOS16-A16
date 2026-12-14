#!/usr/bin/env bash
# 门禁只看：graphics/nvn/replay/rp_draw.c graphics/nvn/tests/t_cap_bytes.c
# 逐笔抓帧读回写盘：文件字节数 = 宽×高×每像素字节（12-01 #220 把赋值挤进注释后全写 0 字节）；负对照
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"; tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT; cd "$repo"
python3 - "$repo" "$tmp" <<'PY'
import re, subprocess, sys, os
repo, D = sys.argv[1:]; os.chdir(repo); cc = os.environ.get('CC', 'cc')
def die(s): print('【红】' + s); sys.exit(1)
mk = open('runtime/tests/mk/nvn_replay.mk').read()
core = re.search(r'^NVN_REPLAY_CORE := (.*?)\n(?=[^ \t])', mk, re.M | re.S)[1].replace('\\\n', ' ').replace('$(NVN_REPLAY_DIR)', 'graphics/nvn/replay').split()
weak = subprocess.check_output([sys.executable, 'tools/weak_link_decl.py', 'flags', 'replay'], text=True).split() if sys.platform == 'darwin' else []
I = ['-I.', '-Igraphics/nvn/gfx/nvn', '-Igraphics/nvn/gfx/nvn/include', '-Igraphics/nvn/gfx/tex', '-Igraphics/nvn/replay', '-Igraphics/nvn/tests']
F = ['-O1', '-g', '-w', '-DS2A_TEST_TS_ALLOC', '-DS2A_TEST_SEL_MEMO', '-std=c11', '-D_DEFAULT_SOURCE']
def build(srcs, out, san=None):
    subprocess.run([cc, *F, *(['-fsanitize=' + san] if san else []), *I, *srcs, 'graphics/nvn/tests/t_cap_bytes.c', 'graphics/nvn/tests/nvn_clear_view_unused.c', *weak, '-lm', '-lpthread', '-o', out], check=True)
def run(b):
    r = subprocess.run([b], capture_output=True, text=True, timeout=120); return r.returncode == 0, r.stdout + r.stderr[-400:]
for san in (None, 'address,undefined'):
    b = D + '/t'; build(core, b, san); ok, out = run(b)
    if not ok: die('用例（%s）：%s' % (san or '不带消毒器', out[-500:]))
    print('%s：%s' % (san or '不带消毒器', ' / '.join(out.strip().splitlines()[-2:])), flush=True)
print('【负对照开始】', flush=True)
src = open('graphics/nvn/replay/rp_draw.c').read()
a = '\n    j->bytes = bytes;   // 12-01 #220'
if src.count(a) != 1: die('负对照锚点失效')
open(D + '/rp_draw.c', 'w').write(src.replace(a, '   // j->bytes = bytes; 12-01 #220'))
build([D + '/rp_draw.c' if x.endswith('/rp_draw.c') else x for x in core], D + '/m'); ok, _ = run(D + '/m')
if ok: die('负对照没变红：赋值挤进注释')
print('负对照 1 个红（赋值挤进注释，即 #220 的写法）'); print('【负对照结束】')
PY
echo 'cap_bytes_test 全过'
