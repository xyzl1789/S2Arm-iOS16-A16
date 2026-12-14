#!/usr/bin/env python3
# 维护方出包机道取社区补丁（--patches）：解包后按 exefs 各模块真构建号向下载站取这一款的统一包（pack/jobs/patches.index_dirs，同启动器作业层 patches.prepare），
#   索引目录交改写阶段（S2A_CPATCH_DIRS），云端管线种子交种子阶段（S2A_PSO_SOURCES_EXTRA）。Windows 道（oneclick_win.py --patches）与 Mac 道（oneclick.sh --patches）共用这一份。
#   调用方已给定（S2A_CPATCH_DIRS 已设 / S2A_CPATCH=none）就不取；取不到只说一句、照常出包（附加功能不挡出包，同 patches.prepare）。
# 命令行：community_env.py <解包目录> <程序号> <ios|mac|android> <缓存目录> → 标准输出 export 行（交 eval），说明走标准错误
import os, shlex, sys, types
from pathlib import Path

R = Path(__file__).resolve().parents[2]


def fetch(x, tid, target, cache, env=os.environ):
    """→ (要设的环境变量 dict, 说明行 list)"""
    if env.get('S2A_CPATCH_DIRS') or env.get('S2A_CPATCH') == 'none':
        return {}, ['社区补丁：已由调用方给定（S2A_CPATCH_DIRS / S2A_CPATCH=none），--patches 不再取']
    sys.path.insert(0, str(R / 'pack/jobs'))
    import patches
    ns = types.SimpleNamespace(private=str(cache), r={})
    try:
        dirs = patches.index_dirs(ns, {'id': tid}, str(Path(x) / 'exefs'), target if target in patches.MOBILE else 'mac')   # 手机包（iOS / 安卓）同一过滤口径
    except Exception as e:   # 查库是附加：任何意外都不挡出包（同 patches.prepare）
        return {}, [f'【黄】社区补丁：取统一包出错，这次不带：{type(e).__name__}: {e}']
    out, say = {}, []
    if dirs:
        out['S2A_CPATCH_DIRS'] = os.pathsep.join(dirs)
    say.append(f'社区补丁：统一包 {len(dirs)} 类索引' + (f'（{"、".join(Path(d).name for d in dirs)}）交改写阶段' if dirs else '，这一款没有对得上本包构建号的条目'))
    # 管线种子（下载站 g/<程序号>.pso.tsv.gz）：index_dirs 只落到 <缓存>/games/<程序号>/pso/cloud.tsv，要交 S2A_PSO_SOURCES_EXTRA 种子阶段才读得到（11-28）
    seed = patches.pso_dir(ns, {'id': tid})
    if seed:
        out['S2A_PSO_SOURCES_EXTRA'] = os.pathsep.join([p for p in env.get('S2A_PSO_SOURCES_EXTRA', '').split(os.pathsep) if p] + [seed])
    rows = sum(sum(1 for l in f.read_bytes().split(b'\n') if l and not l.startswith(b'#')) for f in Path(seed).glob('*.tsv')) if seed else 0
    say.append(f'管线种子：云端 {rows} 行交种子阶段' if seed else '管线种子：云端这一款没有')
    return out, say


if __name__ == '__main__':
    if len(sys.argv) != 5:
        print('用法：community_env.py <解包目录> <程序号> <ios|mac|android> <缓存目录>', file=sys.stderr); sys.exit(2)
    out, say = fetch(*sys.argv[1:5])
    for s in say: print(s, file=sys.stderr)
    for k, v in out.items(): print(f'export {k}={shlex.quote(v)}')
