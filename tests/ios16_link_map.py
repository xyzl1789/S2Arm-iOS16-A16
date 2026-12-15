# SPDX-License-Identifier: Apache-2.0
"""检查有效链接符号来源，拒绝以桥接层弱实现冒充可用的导入入口。"""
import argparse
import re


FULL_PROVIDERS = {
    '_main': 'runtime_src_host_main.c.o',
    '_s2a_shell_library_vc': 'library.o',
    '_s2a_shell_set_play_handler': 'bridge.o',
    '_s2a_shell_play': 'bridge.o',
    '_s2a_shell_install_game': 'ios_app.m.o',
    '_s2a_shell_pick_s2arm': 'ios_app.m.o',
    '_s2a_shell_pick_game_data': 'ios_app.m.o',
}


def verify(lines, full=False):
    objects = {}
    providers = {'_S2A_Init': []}
    if full:
        providers.update({name: [] for name in FULL_PROVIDERS})
        providers['_s2a_compat_main'] = []
    section = ''
    for raw in lines:
        line = raw.strip()
        if line.startswith('# '):
            if line.endswith(':'):
                section = line
            continue
        if section == '# Object files:':
            match = re.fullmatch(r'\[\s*(\d+)\]\s+(.+)', line)
            if match:
                objects[int(match[1])] = match[2]
        elif section == '# Symbols:' and line:
            name = line.rsplit(None, 1)[-1]
            if name not in providers:
                continue
            match = re.fullmatch(r'0x[\da-fA-F]+\s+0x[\da-fA-F]+\s+\[\s*(\d+)\]\s+(\S+)', line)
            if match:
                providers[match[2]].append(objects.get(int(match[1]), '未知对象'))
    services = providers['_S2A_Init']
    if len(services) != 1 or not re.search(r'(?:^|/)libs2a_cs\.a(?:\[[^]]+\])?\(all\.o\)$', services[0]):
        raise ValueError(f'S2A_Init 的有效定义来源不符合预期，实际为 {services}')
    if full:
        if providers['_s2a_compat_main']:
            raise ValueError('完整宿主包含只读入口')
        for name, expected in FULL_PROVIDERS.items():
            actual = providers[name]
            if len(actual) != 1 or actual[0].rsplit('/', 1)[-1] != expected:
                raise ValueError(f'{name} 预期来自 {expected}，实际为 {actual}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('map')
    parser.add_argument('--full', action='store_true')
    args = parser.parse_args()
    try:
        with open(args.map, encoding='utf-8', errors='replace') as stream:
            verify(stream, full=args.full)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'::error::{exc}\n')
    print('已确认 NativeAOT 服务及游戏库入口来源' if args.full else '已确认 S2A_Init 来自 libs2a_cs.a 的 all.o')
