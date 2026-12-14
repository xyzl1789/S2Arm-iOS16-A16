#!/usr/bin/env python3
# 整份直连出库遇到「本链不支持的 NVN 结构」只丢那一支、库照出的单测：python3 t_dsh_struct_gap.py，约 30 秒（首次要编 dsh_batch）
#   12-02 D-8H5R：01002EF0180E0000 / 010021801DD26000各 1 支顶点着色器「without a VertexB part in the expected place」，Build.cs 原先整份停（退 1），
#   为的是让 direct_lib 退 3「本款走通用」；10-30 起直连单轨不再退通用 → 一支着色器挡住整款出包（出包失败在「编译着色器库」）。
#   三种结构缺口（VertexB 缺、计算码区头不为零、MSL 没有 main0）在 Build.cs 走同一处判断，夹具取最好造的一种：计算码区以 79563412 开头、
#   +0x30..+0x100 不全为零（Dsh.cs 报「compute code area … not all zero」）。夹具现造、不含游戏数据。
#   期望按需求手写：退出 0；好的那支 Mac 三样 / iOS 两样都在；_b_build.json 好的 ok、坏的不是 ok 且原因以「compute code area」开头；
#   输出里没有「[RED] <坏键>: compute code area」整份停住行。改前（Build.cs 整份停）：退 1、有那行 → 本测红
import json, os, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__)); R = os.path.abspath(os.path.join(HERE, '../../../..')); TOOLS = os.path.join(R, 'translator')
TID = '0100000000fb0000'; KG, KB = 'bbbb000000000001', 'bbbb000000000002'
DSX = os.environ.get('DSX_LIB') or os.path.join(R, 'build/dsx/libdsx.dylib')
if not os.path.exists(DSX): print(f'✗ t_dsh_struct_gap：缺 {DSX}（先 make -C graphics/dsx；DSX_LIB 可改）'); sys.exit(1)
sys.path.insert(0, TOOLS)
import dsh_batch, spvc_inproc
CMD, _ = dsh_batch.get(); SPVC = spvc_inproc.lib_path()
fails = []
def check(cond, msg):
    print(('  ✓ ' if cond else '  ✗ ') + msg)
    if not cond: fails.append(msg)

SCHED, EXIT, BRA, NOP = 0x001F8000FFE007E0, 0xE30000000007000F, 0xE2400FFFFF87000F, 0x50B0000000070F00
def code_of(ins):
    ins = ins + [NOP] * (-len(ins) % 3)
    return b''.join(struct.pack('<4Q', SCHED, *ins[i:i + 3]) for i in range(0, len(ins), 3))
def record(code):   # 包记录：BTCDBTCD + 0x30 头（+0x28 控制段长、+0x2c 代码区长）+ 代码区 + 控制段（魔数 34127698，+0x700 c1 起止 = 代码区长度，即没有 c1）
    ctl = bytearray(bytes.fromhex('34127698') + bytes(0x800)); struct.pack_into('<2I', ctl, 4 + 0x700, len(code), len(code))
    hdr = bytearray(0x30); struct.pack_into('<2I', hdr, 0x28 - 8, len(ctl), len(code))
    return b'BTCDBTCD' + bytes(hdr) + code + bytes(ctl)
good = code_of([EXIT, BRA])
bad = bytearray(b'\x79\x56\x34\x12' + bytes(0xfc)); bad[0x40] = 1; bad = bytes(bad) + good   # 码区头魔数在、+0x40 有一个非零字节

t = tempfile.mkdtemp(prefix='t_dsh_struct_gap_'); P = os.path.join(t, 'prof', TID); os.makedirs(P); PKG = os.path.join(t, 'pkg'); os.makedirs(PKG)
open(os.path.join(PKG, 'cs_t.bin'), 'wb').write(record(good) + record(bad))
open(os.path.join(P, 'shader_map.tsv'), 'w').write(f'cs_t.bin\t0\tcompute\t{KG}\tt#0\ncs_t.bin\t1\tcompute\t{KB}\tt#1\n')
open(os.path.join(P, 'shader_facts.tsv'), 'w').write(f'{KG}\t{{"local":[16,1,1],"shared":0}}\n{KB}\t{{"local":[16,1,1],"shared":0}}\n')
for n, body in (('game.tsv', f'title_id\t{TID}\nprogram_id\t{TID}\nname\tt_dsh_struct_gap\n'), ('shader_pairs.tsv', '# none\n'), ('bf_want.tsv', '# none\n'),
                ('se_want.tsv', '# none\n'), ('shader_map.tsv.conflicts.tsv', '# none\ndm_ctl_sha16\tchosen_pc\tclass\tcandidates\trecords\n')):
    open(os.path.join(P, n), 'w').write(body)

rows = os.path.join(t, 'rows.tsv')
r = subprocess.run([sys.executable, os.path.join(TOOLS, 'dmsh_chain.py'), '--build-env', rows], capture_output=True, text=True,
                   env=dict(os.environ, DM_GAMES_DIR=os.path.join(t, 'prof'), DM_GAMES_FIRST='1', DM_GAME=TID))
c = r.stdout.strip().split('\t')
if r.returncode or len(c) != 3: print(r.stdout + r.stderr); print('✗ t_dsh_struct_gap：dmsh_chain.py --build-env 没给出「链号\\t程序号\\t摘要」'); sys.exit(1)
chain, game, inp = c
a = [*CMD, 'build', '--pkg', PKG, '--profile', P, '--game', game, '--chain', chain, '--inputs', inp, '--profile-rows', rows,
     '--out', os.path.join(t, 'mac'), '--iosout', os.path.join(t, 'ios'), '--cas', os.path.join(t, 'cas'), '--dsx', DSX, '--spvc', SPVC,
     '-j', '2', '--lock', os.path.join(TOOLS, 'dmsh_chain.lock')]
env = dict(os.environ); env.pop('S2A_PROGRESS', None)
r = subprocess.run(a, capture_output=True, text=True, env=env); o = r.stdout + r.stderr
mac, ios = os.path.join(t, 'mac', 'b-' + chain), os.path.join(t, 'ios', 'b-' + chain)
def names(d, ext): return {n[:16] for n in (os.listdir(d) if os.path.isdir(d) else []) if n.endswith('_b.' + ext)}
bjp = os.path.join(mac, '_b_build.json'); bj = {x['key']: x for x in json.load(open(bjp))} if os.path.exists(bjp) else {}
check(r.returncode == 0, f'① 一支结构缺口不挡整份：退出 {r.returncode}（期望 0）')
check(f'[RED] {KB}: compute code area' not in o, '② 输出里没有整份停住行「[RED] <坏键>: compute code area」')
check(all(names(mac, e) == {KG} for e in ('metal', 'metallib', 'json')) and all(names(ios, e) == {KG} for e in ('metallib', 'json')),
      f'③ 好的那支出库：Mac {sorted(names(mac, "metallib"))} / iOS {sorted(names(ios, "metallib"))}（期望只有 {KG}）')
kb = bj.get(KB, {})
check(bj.get(KG, {}).get('st') == 'ok' and kb.get('st') not in (None, 'ok') and str(kb.get('err', '')).startswith('compute code area'),
      f'④ _b_build.json：好 {bj.get(KG, {}).get("st")}、坏 {kb.get("st")} / {str(kb.get("err", ""))[:60]}（期望 ok / 非 ok、原因以 compute code area 开头）')
if fails: print(o[-2000:])
print('✓ t_dsh_struct_gap 全过' if not fails else f'✗ t_dsh_struct_gap {len(fails)} 项不过'); sys.exit(1 if fails else 0)
