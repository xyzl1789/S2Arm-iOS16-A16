#!/usr/bin/env python3
"""通道外部依赖只挡片元后，「此前还没对顶点阶段可见的写」靠 nvn_vk_dq.inc 的包装按命令种类记（dq_pd_kind）。本测静态核这条路不漏：
  ① 包装表 DQ_CMDS 里每个会写内存的命令（拷贝 / 填充 / 更新 / 清图 / 解析 / 派发 / 结束通道 / 结束变换反馈）都在 dq_pd_kind 里有一个种类
  ② 两个包装入口宏（DQ_BEGIN、W_NOARG）都调 DQ_PD —— 不管包装开关开没开都记
  ③ 后端（android/native/nvn 下除 nvn_vk_dq.inc 以外的文件）不直接调真入口 r_vkCmd*（绕过包装就记不上）
  ④ 计算写的可见性只归一处管：只有回放派发入口 nvn_gpu_dispatch 在 vkCmdDispatch* 两侧置 / 清 g_pd_replay_dispatch（回放核心发布，pd 不记）；
     其它派发处（后端内部的 BC / ASTC 解码、D24 回读、解排、冷路径守卫）不许置它（置了兜底就漏掉内部写）；dq_pd_kind 的派发分支看这个标记
负对照：从 dq_pd_kind 里删掉一个写命令 / 从 W_NOARG 里删掉 DQ_PD / 内部派发处也置标记，本测必须红（--neg 自检）。"""
import re, sys
from pathlib import Path
R = Path(__file__).resolve().parents[2]
DQ = R / 'android/native/nvn/nvn_vk_dq.inc'
WRITE = re.compile(r'^vkCmd(Copy\w*|Blit\w*|Fill\w*|Update\w*|Clear(Color|DepthStencil)Image|Resolve\w*|Dispatch\w*|EndRenderPass|EndRendering|EndTransformFeedbackEXT)$')

def check(src):
    bad = []
    m = re.search(r'#define DQ_CMDS\(X\)(.*?)\n#define', src, re.S)
    cmds = re.findall(r'X\((\w+)\)', m.group(1))
    writes = [c for c in cmds if WRITE.match(c)]
    k = re.search(r'static DQ_U uint32_t dq_pd_kind\(int op\) \{(.*?)\n\}', src, re.S)
    kinds = set(re.findall(r'case OP_(\w+):', k.group(1))) if k else set()
    for c in writes:
        if c not in kinds: bad.append(f'① 写命令 {c} 不在 dq_pd_kind 里')
    for mac in ('#define DQ_BEGIN(', '#define W_NOARG('):
        line = next((l for l in src.splitlines() if l.startswith(mac)), '')
        if 'DQ_PD(' not in line: bad.append(f'② {mac[8:-1]} 不调 DQ_PD')
    return writes, bad

BV = R / 'android/native/nvn/backend_vulkan.c'
def check_dispatch(dq, files):   # ④ files：{文件名: 内容}
    bad = []
    k = re.search(r'case OP_vkCmdDispatch: case OP_vkCmdDispatchIndirect: return ([^;]*);', dq)
    if not k or 'g_pd_replay_dispatch' not in k.group(1): bad.append('④ dq_pd_kind 的派发分支不看 g_pd_replay_dispatch')
    bv = files.get('backend_vulkan.c', '')
    m = re.search(r'\nvoid nvn_gpu_dispatch\(nvn_gpu_cmd ch.*?\n\}', bv, re.S)
    body = m.group(0) if m else ''
    if not re.search(r'g_pd_replay_dispatch = 1;.*vkCmdDispatchIndirect\(.*vkCmdDispatch\(.*g_pd_replay_dispatch = 0;', body, re.S):
        bad.append('④ nvn_gpu_dispatch 没在两种派发两侧置 / 清 g_pd_replay_dispatch')
    for name, txt in files.items():
        t = txt.replace(body, '') if name == 'backend_vulkan.c' else txt
        if re.search(r'g_pd_replay_dispatch\s*=\s*1', t): bad.append(f'④ {name}：回放派发入口以外置了 g_pd_replay_dispatch（内部写会漏出兜底）')
    return bad

def main():
    src = DQ.read_text('utf-8')
    writes, bad = check(src)
    for f in sorted((R / 'android/native/nvn').glob('*')):
        if f.suffix in ('.c', '.inc', '.h') and f.name != 'nvn_vk_dq.inc':
            for i, l in enumerate(f.read_text('utf-8', 'replace').splitlines(), 1):
                if re.search(r'\br_vkCmd\w+\s*\(', l): bad.append(f'③ {f.name}:{i} 直接调真入口：{l.strip()[:80]}')
    files = {f.name: f.read_text('utf-8', 'replace') for f in sorted((R / 'android/native/nvn').glob('*')) if f.suffix in ('.c', '.inc') and f.name != 'nvn_vk_dq.inc'}
    bad += check_dispatch(src, files)
    if '--neg' in sys.argv:   # 负对照：两种删法都必须被抓到（反证输出包在标记之间，门禁红步摘要据此剔除）
        print('【负对照开始】')
        i0 = src.index('static DQ_U uint32_t dq_pd_kind(int op) {'); i1 = src.index('\n}', i0)
        n1 = check(src[:i0] + src[i0:i1].replace('case OP_vkCmdFillBuffer: ', '', 1) + src[i1:])[1]
        n2 = check(re.sub(r'(#define W_NOARG\(f\)[^\n]*?)DQ_PD\(OP_##f\); ', r'\1', src, count=1))[1]
        f3 = dict(files); f3['backend_vulkan_deswizzle.inc'] = f3['backend_vulkan_deswizzle.inc'].replace('    vkCmdDispatch(c->cb, (uint32_t)groups, 1, 1);', '    g_pd_replay_dispatch = 1; vkCmdDispatch(c->cb, (uint32_t)groups, 1, 1);', 1)
        n3 = check_dispatch(src, f3)
        ok = any('vkCmdFillBuffer' in b for b in n1) and any('W_NOARG' in b for b in n2) and any('deswizzle' in b for b in n3)
        print('负对照：' + ('删 dq_pd_kind 一项 / 删 W_NOARG 的 DQ_PD / 解排处也置回放标记 都变红' if ok else f'没变红 {n1} {n2} {n3}'))
        print('【负对照结束】')
        if not ok: sys.exit(1)
    print(f'包装表里写命令 {len(writes)} 个：{" ".join(writes)}')
    for b in bad: print('✗ ' + b)
    print('nvk_pass_dep_wrap_test：' + ('全部通过' if not bad else f'{len(bad)} 项不通过'))
    sys.exit(1 if bad else 0)
main()
