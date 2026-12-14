#!/usr/bin/env python3
# 没有深度 / 模板附件的遍里片元不写深度 / 模板（12-05；S2A.Dsh DshCompiler.FsFout 的 ND_DECL，graphics/tools/direct/dsh/Dsh.cs，经 dsh_cmp --fn fs_fout 调）。期望按契约手写：
#   ① 改写：写深度的片元多出单独一行 S2A_ND（编号 104）与 S2A_DEPTH_ON / S2A_STENCIL_ON 派生常量，深度成员挂 S2A_DEPTH_ON；不写深度的不加这一行；再改一次不变
#   ② 成批合编（Unity.Src）：两支写深度、一支不写的拼一批，S2A_ND 那一行、S2A_AT 那一行各只一次；单键批里 S2A_ND 也在全局（命名空间之外，#2253 黑块的成因）
#   ③ GPU（t_fs_nd_run，本机 Metal）：写深度的入口常量字典有编号 104、裸名 S2A_ND 的常量，不写的没有（单支、同批多键、单键批三种）；常量按编号设（同宿主）；写深度入口：没有深度附件时不给常量建不出（反证，即 Mac 上那笔绘制被跳过 / iPhone 归档拒收），
#      给 S2A_ND = 1 建得出、能进二进制归档；有深度附件时不给常量照常建得出（改前行为不变）。不写深度的入口四种都建得出
# 反证：改前的翻译器（DSH_CMP_DLL 指向改前编的 dsh_cmp）① ③ 不符。用法：t_fs_nd.py
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__)); R = os.path.abspath(os.path.join(HERE, '../../../..')); sys.path.insert(0, HERE); import dshfn
sys.path.insert(0, os.path.join(R, 'translator')); import dsh_batch
HEAD = '#include <metal_stdlib>\n#include <simd/simd.h>\n\nusing namespace metal;\n\n'
FSD = (HEAD + 'struct main0_out\n{\n    float4 m_0 [[color(0)]];\n    float gl_FragDepth [[depth(any)]];\n};\n\nstruct main0_in\n{\n    float4 m_0 [[user(locn0)]];\n};\n\n'
       'fragment main0_out main0(main0_in in [[stage_in]])\n{\n    main0_out out = {};\n    out.m_0 = in.m_0;\n    out.gl_FragDepth = 0.5;\n    return out;\n}\n\n')
FSP = FSD.replace('    float gl_FragDepth [[depth(any)]];\n', '').replace('    out.gl_FragDepth = 0.5;\n', '')
ND = 'constant uint S2A_ND [[function_constant(104)]];'
fails = []
def ck(what, cond):
    print(('✓ ' if cond else '✗ ') + what)
    if not cond: fails.append(what)

r = dshfn.batch([('fs_alpha_ms', [FSD]), ('fs_alpha_ms', [FSP])])
if any('ok' not in x for x in r): print('✗ fs_alpha_ms 报错：', [x.get('err') for x in r]); sys.exit(1)
r = dshfn.batch([('fs_fout', [r[0]['ok']]), ('fs_fout', [r[1]['ok']])])
if any('ok' not in x for x in r): print('✗ dsh_cmp --fn fs_fout 报错：', [x.get('err') for x in r]); sys.exit(1)
a, p = (x['ok'] for x in r)
nd_line = next((l for l in a.split('\n') if l.startswith(ND)), '')
ck('① 写深度：S2A_ND 单独一行、带两个派生开关', bool(nd_line) and 'S2A_DEPTH_ON' in nd_line and 'S2A_STENCIL_ON' in nd_line and a.count(ND) == 1)
ck('① 深度成员挂 S2A_DEPTH_ON', '    float gl_FragDepth [[depth(any), function_constant(S2A_DEPTH_ON)]];\n' in a)
ck('① 不写深度：没有 S2A_ND', ND not in p)
ck('① 再改一次不变（幂等）', dshfn.fn('fs_fout', a) == a)

def unity_src(items):
    with tempfile.TemporaryDirectory(prefix='t_fs_nd_u_') as td:
        args = []
        for i, (k, txt) in enumerate(items):
            f = os.path.join(td, f'{i}.metal'); open(f, 'w').write(txt); args += [k, f]
        o = os.path.join(td, 'u.metal'); rr = subprocess.run([*dsh_batch.get()[0], '--unity', 'src', o, *args], capture_output=True, text=True)
        if rr.returncode: print('✗ dsh_batch --unity src 报错：' + (rr.stdout + rr.stderr).strip()[-300:]); sys.exit(1)
        return open(o).read()
u = unity_src([('aaaaaaaaaaaaaaaa', a), ('bbbbbbbbbbbbbbbb', a), ('cccccccccccccccc', p)])
at_line = next((l for l in a.split('\n') if l.startswith('constant int S2A_AT [[function_constant(100)]];')), '')
ck('② 同批多键：S2A_ND 行、S2A_AT 行各一次', u.count(nd_line) == 1 and u.count(at_line) == 1 and u.count(ND) == 1)
u1 = unity_src([('dddddddddddddddd', a)])   # 单键批（#2253：单键批里没提到全局的常量名成了 n<键>::…，宿主设不上）
ck('② 单键批：S2A_ND 行在命名空间之外（全局）', u1.count(ND) == 1 and u1.index(ND) < u1.index('namespace n'))

with tempfile.TemporaryDirectory(prefix='t_fs_nd_') as t:
    exe = os.path.join(t, 'run'); c = subprocess.run(['clang', '-fobjc-arc', '-framework', 'Metal', '-framework', 'Foundation', '-o', exe, os.path.join(HERE, 't_fs_nd_run.m')], capture_output=True, text=True)
    if c.returncode: print('✗ t_fs_nd_run 编不过：' + c.stderr[-400:]); sys.exit(1)
    got = {}
    for nm, txt, ents in (('a.metal', a, ['main0']), ('p.metal', p, ['main0']), ('u.metal', u, ['saaaaaaaaaaaaaaaa_main0', 'sbbbbbbbbbbbbbbbb_main0', 'scccccccccccccccc_main0']),
                          ('u1.metal', u1, ['sdddddddddddddddd_main0'])):
        f = os.path.join(t, nm); open(f, 'w').write(txt)
        out = subprocess.run([exe, f, *ents], capture_output=True, text=True).stdout
        if 'LIB FAIL' in out: print(f'✗ {nm} 编不过：' + out[-400:]); fails.append(nm); continue
        for m in re.finditer(r'^CASE (\S+) (\S+) (\S+)$', out, re.M): got[(nm, m.group(1), m.group(2))] = m.group(3)
    want_d = {'FC': 'ND', 'none_nodepth': 'FAIL', 'nd1_nodepth': 'OK', 'ARCH': 'OK', 'none_depth': 'OK', 'nd1_depth': 'OK'}
    want_p = {'FC': '-', 'none_nodepth': 'OK', 'nd1_nodepth': 'OK', 'ARCH': 'OK', 'none_depth': 'OK', 'nd1_depth': 'OK'}
    for nm, ent, w in (('a.metal', 'main0', want_d), ('p.metal', 'main0', want_p), ('u.metal', 'saaaaaaaaaaaaaaaa_main0', want_d), ('u.metal', 'sbbbbbbbbbbbbbbbb_main0', want_d), ('u.metal', 'scccccccccccccccc_main0', want_p), ('u1.metal', 'sdddddddddddddddd_main0', want_d)):
        bad = {k: got.get((nm, ent, k)) for k in w if got.get((nm, ent, k)) != w[k]}
        ck(f'③ {nm} {ent}：{len(w)} 例对手写期望' + (f'，不符 {bad}' if bad else ''), not bad)
print(('✓ t_fs_nd：全过' if not fails else f'✗ t_fs_nd：{len(fails)} 项不符'))
sys.exit(1 if fails else 0)
