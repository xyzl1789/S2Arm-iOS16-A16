#!/bin/bash
# 门禁覆盖：tools/patch_index.py tools/patch_pack.py
# nxnative 上游转换单测（tools/patch_index.py nxnative_rows / tools/patch_pack.py，约 2 秒）：bash tests/patch_nxnative_test.sh
# 假镜像：seedds__nxnative 下手写几份 dm/games/<程序号>/patches.py，另放一个普通上游的同构建号帧率 pchtxt。期望全部按规则手写：
#   CUTS 每个构建号整组生成一份 pchtxt（@nsobid 精确、offset_shift 0x100 = 映像偏移），我方解析器读回的改字 = 手写新字节；
#   组里有缩小地址空间预留的改字 → 整组不收；CUTS 不是字面量 → 不收；MATCH_* / FRAME_STEP 不收；挂起款不收；对方代码不执行；
#   同输入同输出；统一包里同一款同类条目 nxnative 排在原有上游之后。
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
python3 - "$H" "$T" <<'PY'
import gzip, json, os, subprocess, sys
H, T = sys.argv[1], sys.argv[2]
sys.path.insert(0, H + '/tools'); sys.path.insert(0, H + '/pack')
import patch_index as P, cpatch
bad = 0
def ck(name, got, want):
    global bad
    ok = got == want; bad |= not ok; print(('通 ' if ok else '不通 ') + f'{name}：期望 {want}，实得 {got}')
M = T + '/mirror'; N = M + '/seedds__nxnative'; os.makedirs(N)
open(N + '/LICENSE', 'w').write('MIT License\n')
B1, B2, B3, B4, B5 = 'A' * 32, 'B' * 32, 'C' * 32, 'D' * 32, 'E' * 32
games = {
  '0100000000A10000': (f"import struct\nopen({T + '/executed'!r}, 'w')\nCUTS = {{\n  '{B1.lower()}': [\n"
                       "    (0x1000, '1f0d0071', '1f090071', 'frame limiter: cmp w8,#3 -> #2'),\n"
                       "    (0x2004, 'aabbccdd', '1f2003d5', 'present interval 2 -> 1'),\n  ],\n}\n"
                       "MATCH_CUTS = {'main': [(1, 2)]}\nFRAME_STEP = {'x': None}\n", 'Game A'),
  '0100000000A20000': (f"CUTS = {{'{B2}': [(0x300, '00000000', '20008052', 'queue push: dmb ishst')]}}\n", 'Game B'),
  '0100000000A30000': (f"CUTS = {{'{B3}': [(0x10, '00000000', '11111111', 'malloc address region: 60 GB to 4 GB'),\n"
                       "                    (0x14, '00000000', '22222222', 'first free range movk w1')]}\n", 'Game C'),
  '0100000000A60000': (f"CUTS = {{'{B1}': [(0x10, '00000000', '11111111', 'frame step')]\n", 'Game F'),
  '0100000000A40000': (f"X = 1\nCUTS = {{'{B4}': [(0x10 + X, '00000000', '11111111', 'frame step')]}}\n", 'Game D'),
  '0100726014352000': (f"CUTS = {{'{B5}': [(0x10, '00000000', '11111111', 'frame step')]}}\n", 'Game E'),
  '0100000000A70000': (f"CUTS = {{'{B2}': [(0x10, '00000000', '11111111', 'offline allowed (last online within 30 days)')]}}\n", 'Game G'),
  '0100000000A90000': ("CUTS = {'909e904af78ac1b8deefe97ab2ccdb51': [(0x10, '080040f9', 'c0035fd6', 'task release -> ret')]}\n", 'Game J'),
  '0100000000A80000': ("CUTS = {'main': [(0x10, '00000000', '11111111', 'frame step')], 'abcd': [(0x10, '00000000', '11111111', 'frame step')]}\n", 'Game H'),
}
for tid, (src, name) in games.items():
    os.makedirs(f'{N}/dm/games/{tid}'); open(f'{N}/dm/games/{tid}/patches.py', 'w').write(src)
    open(f'{N}/dm/games/{tid}/game.tsv', 'w').write(f'title_id\t{tid}\nname\t{name}\n')
O = M + '/zzz__fps'; os.makedirs(O + '/0100000000A10000/exefs')
open(O + '/0100000000A10000/exefs/1.0.0.pchtxt', 'w').write(f'@nsobid-{B1}\n# 60 FPS\n@flag offset_shift 0x100\n@enabled\n00009000 1F2003D5\n@stop\n')
c40 = 'c' * 40
open(M + '/SOURCES.tsv', 'w').write(f'来源\tURL\t提交号\nseedds__nxnative\tu\t{c40}\nzzz__fps\tu\t{c40}\n')
import contextlib, io
err = io.StringIO()
with contextlib.redirect_stderr(err):
    rows = P.nxnative_rows(N, c40, 'MIT License')
by = {(r['gids'][0], r['cat']): r for r in rows}
ck('① 帧率组一份、cat fps、目标 60、构建号精确', [(r['gids'][0], r['cat'], r['target_fps'], r['bids']) for r in rows if r['gids'][0] == '0100000000A10000'],
   [('0100000000A10000', 'fps', '60', [B1])])
bid, secs = cpatch.parse_pchtxt(by[('0100000000A10000', 'fps')]['_data'].decode())
ck('② 我方解析器读回：构建号、一段、无坏行', (bid, len(secs), secs[0]['bad']), (B1, 1, ''))
ck('③ 读回改字 = 手写新字节（偏移是映像偏移）', sorted(secs[0]['writes']), [(0x1000, bytes.fromhex('1f090071')), (0x2004, bytes.fromhex('1f2003d5'))])
ck('④ 修复组 cat other、不带目标帧率', (by[('0100000000A20000', 'other')]['target_fps'], by[('0100000000A20000', 'other')]['license']), ('', 'MIT License'))
ck('⑤ 组里有缩小地址空间的改字 → 整组不收（含说明里没写地址的那条）', [r for r in rows if r['gids'][0] == '0100000000A30000'], [])
ck('⑥ CUTS 不是字面量 → 不收、报一行（不求值）', ([r for r in rows if r['gids'][0] == '0100000000A40000'], 'dm/games/0100000000A40000/patches.py 解析不了' in err.getvalue()), ([], True))
ck('⑭ patches.py 语法错 → 这款不收、整库照常', [r for r in rows if r['gids'][0] == '0100000000A60000'], [])
ck('⑦ 程序号钉住的不引入款（绕开在线账号验证）不收', [r for r in rows if r['gids'][0] == '0100726014352000'], [])
ck('⑦b 说明里是放行在线账号验证的整组不收（没钉程序号也认）', [r for r in rows if r['gids'][0] == '0100000000A70000'], [])
ck('⑮ 构建号键不是 32 位十六进制（main / 短号）不生成', [r for r in rows if r['gids'][0] == '0100000000A80000'], [])
ck('⑧ 对方代码没执行', os.path.exists(T + '/executed'), False)
ck('⑨ 来源记 patches.py 原处、成员名带构建号与类别', (by[('0100000000A10000', 'fps')]['path'], by[('0100000000A10000', 'fps')]['member']),
   ('dm/games/0100000000A10000/patches.py', f'{B1}.fps.pchtxt'))
ck('⑩ 同输入同输出', [r['sha256'] for r in P.nxnative_rows(N, c40, 'MIT License')], [r['sha256'] for r in rows])
ck('⑪ 老的元数据索引（不带字节）不收 nxnative', [r['repo'] for r in P.scan(M) if r['repo'] == P.NXNATIVE], [])
env = dict(os.environ, S2A_PATCH_INDEX_NO_GH='1')
subprocess.run([sys.executable, H + '/tools/patch_pack.py', M, T + '/out'], check=True, capture_output=True, env=env)
items = json.load(gzip.open(T + '/out/g/0100000000A10000.json.gz'))['items']
ck('⑫ 同构建号库里已有别的帧率补丁：nxnative 那份备选、不进发布包，只留原有一份', [i['source']['repo'] for i in items if i['cat'] == 'fps'], ['zzz/fps'])
ck('⑫b 备选的只是撞构建号的那份：别款修复照发', [i['source']['repo'] for i in json.load(gzip.open(T + '/out/g/0100000000A20000.json.gz'))['items']], [P.NXNATIVE])
ck('⑫c 我方已有这个构建号的修补表（runtime/fix/909e904af78ac1b8.tsv）：nxnative 同构建号修复备选、不发布', os.path.exists(T + '/out/g/0100000000A90000.json.gz'), False)
import io as _io, contextlib as _cl
_e = _io.StringIO()
with _cl.redirect_stderr(_e):
    pub_nd, alt_nd = P.nxn_alternates([dict(repo=P.NXNATIVE, cat='other', bids=[B2], gids=['0100000000A20000'])], fix_dir=T + '/no_such_dir')
ck('⑫d 看不到我方修补表目录：修复类一律不发布、报红（不当「没有修补表」）', (len(pub_nd), len(alt_nd), '【红】' in _e.getvalue()), (0, 1, True))
items_b = json.load(gzip.open(T + '/out/g/0100000000A20000.json.gz'))['items']
ck('⑬ 统一包条目字节 = 生成的 pchtxt', [i['sha256'] for i in items_b], [by[('0100000000A20000', 'other')]['sha256']])
sys.exit(1 if bad else 0)
PY
rc=$?; [ $rc = 0 ] && echo "✓ t_patch_nxnative 全通过" || echo "✗ t_patch_nxnative 有不通过"; exit $rc
