# SPDX-License-Identifier: Apache-2.0
"""确认只读宿主的服务入口来自实际载入的 NativeAOT 归档成员。"""
import re
import sys


def verify(lines):
    objects = {}
    providers = []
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
        elif section == '# Symbols:' and line.endswith('_S2A_Init'):
            match = re.fullmatch(r'0x[\da-fA-F]+\s+0x[\da-fA-F]+\s+\[\s*(\d+)\]\s+_S2A_Init', line)
            if match:
                providers.append(objects.get(int(match[1]), '未知对象'))
    if len(providers) != 1 or not re.search(r'(?:^|/)libs2a_cs\.a(?:\[[^]]+\])?\(all\.o\)$', providers[0]):
        raise ValueError(f'S2A_Init 的有效定义来源不符合预期，实际为 {providers}')


if __name__ == '__main__':
    try:
        with open(sys.argv[1], encoding='utf-8', errors='replace') as stream:
            verify(stream)
    except (OSError, ValueError) as exc:
        print(f'::error::{exc}')
        sys.exit(1)
    print('已确认 S2A_Init 来自 libs2a_cs.a 的 all.o')
