#!/usr/bin/env python3
"""两件套组装桥（builder 专用）：package.py 交付 program/ + pack/，这里调上游
pack/targets/android/adapter.deliver 打成 <名字>.s2arm + <名字>.img。

上游的完整作业层 adapter.build 依赖启动器的游戏库 / 作业框架（library、任务上下文、点按台
账）；builder 没有那套东西，只取它末段的 deliver（容器格式、s2arm.json、配对改名全在上游
函数里，这里不重实现——格式是手机通用 App 认的跨端契约，必须同一份代码产出）。

stdout 恰好一行 JSON（PortEvents 的 result 形状，app 侧直接喂状态机）：
  {"ev":"result","ok":true,"target":"android","s2arm":…,"img":…,"folder":…,
   "outputBytes":…,"titleId":…,"name":…,"packId":…}
失败：stderr 人话 + 退非零（app 侧按构建失败呈现，不静默）。
"""
import argparse
import json
import sys
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--tool', required=True, help='载荷里的上游源码树根 tool/s2a')
    ap.add_argument('--program', required=True, help='package.py 交付的 program/')
    ap.add_argument('--pack', required=True, help='package.py 交付的 pack/')
    ap.add_argument('--engine', required=True, help='Binaries/Android/engine（packed_by 读 engine.json）')
    ap.add_argument('--out', required=True, help='两件套落点目录（buildOut/delivery）')
    ap.add_argument('--name', default='', help='卡名（构建源文件名；App 侧显示与重建记忆的口径）')
    ap.add_argument('--img', default='', help='game.img 所在（oneclick.sh --img-dir 直接写到落点那块盘上的，取 result 事件的 img）；缺省 <pack>/game.img。'
                    '要与 --out 同一挂载：两件套的 .img 由它同目录改名而来，不拷字节')
    a = ap.parse_args()

    tool = Path(a.tool).resolve()
    sys.path.insert(0, str(tool))                 # pack.*
    jobs = tool / 'pack' / 'jobs'
    sys.path.insert(0, str(jobs))                 # jobs 内部裸互相 import（core/install/…）

    pack = Path(a.pack).resolve()
    artifact = json.loads((pack / 'game-build-artifact.json').read_text(encoding='utf-8'))
    gid = artifact.get('titleId') or ''
    if len(gid) != 16:
        print(f'two_piece: game-build-artifact.json 读不出 titleId（拿到 {gid!r}）', file=sys.stderr)
        return 2
    # pack_id 在 deliver 之前读：deliver 末尾会 rmtree 掉 program 的父目录（真实布局 =
    # android-delivery 整棵，连 pack/ 一起），之后再读就是 FileNotFoundError（Mac 冒烟实测踩过）
    pack_id = json.loads((pack / 'manifest.json').read_text(encoding='utf-8'))['index_sha256']

    # adapter.deliver → catalogue 只要 c.engine 与 c.catalog()（s2arm_name 查重）；
    # builder 单款单任务，目录里只有它自己，不存在撞名。
    from pack.targets.android import adapter

    class Shim:
        pass

    c = Shim()
    c.engine = Path(a.engine).resolve()
    name = a.name or gid
    c.catalog = lambda: {'games': [{'id': gid, 'name': name}]}
    out = Path(a.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    s2arm, img = adapter.deliver(c, gid, {'id': gid, 'name': name}, out, Path(a.program).resolve(), pack,
                                 Path(a.img).resolve() if a.img else None)
    # 回执落盘（<名字>.json）：app 交付层（PlacementState.readSidecar）从这里读 titleId /
    # 两件套路径 / packId——stdout 那份给 runner 状态机，这份给交付层，两份内容一致。
    receipt = out / f'{s2arm.name}.json'
    receipt.write_text(json.dumps({
        'ev': 'result', 'ok': True, 'target': 'android', 'titleId': gid, 'name': name,
        's2arm': str(s2arm), 'img': str(img), 'folder': str(out),
        'outputBytes': s2arm.stat().st_size + img.stat().st_size, 'packId': pack_id,
    }, ensure_ascii=False, indent=1), encoding='utf-8')
    print(json.dumps({
        'ev': 'result', 'ok': True, 'target': 'android',
        's2arm': str(s2arm), 'img': str(img), 'folder': str(out),
        'outputBytes': s2arm.stat().st_size + img.stat().st_size,
        'titleId': gid, 'name': name, 'packId': pack_id,
    }, ensure_ascii=False), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
