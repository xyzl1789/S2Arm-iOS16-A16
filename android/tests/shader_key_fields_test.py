#!/usr/bin/env python3
"""着色器合并键（backend_vulkan.c shader_content_key）必须用到装载参数三个结构体的每个字段：头文件里加了字段、取键函数没跟着加就红。"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / 'graphics/nvn/gfx/nvn/nvn_backend.h'
SOURCE = ROOT / 'android/native/nvn/backend_vulkan.c'
STRUCTS = {'nvn_gpu_shader_src': 's', 'nvn_gpu_layout': 'l', 'nvn_gpu_layout_ent': 'e'}   # 结构体 → 取键函数里的变量名


def strip(text):
    return re.sub(r'//[^\n]*', '', re.sub(r'/\*.*?\*/', '', text, flags=re.S))


def fields(header, name):
    m = re.search(r'typedef struct \{([^{}]*)\}\s*' + name + r'\s*;', header)
    assert m, f'头文件里找不到 {name}'
    out = []
    for decl in m.group(1).split(';'):
        decl = re.sub(r'\[[^\]]*\]', '', decl).strip()
        if decl:
            first, *rest = decl.split(',')
            out += [re.findall(r'\w+', first)[-1]] + [re.findall(r'\w+', r)[-1] for r in rest]
    return out


def missing(header, source):
    body = re.search(r'static void shader_content_key\(.*?\n\}', source, re.S)
    assert body, '找不到 shader_content_key'
    body = body.group(0)   # s->blob 经摘要参数 blob_sha 进来，函数里按注释写明
    return [f'{n}.{f}' for n, v in STRUCTS.items() for f in fields(header, n) if not re.search(rf'\b{v}->{f}\b', body)]


header, source = strip(HEADER.read_text()), SOURCE.read_text()
bad = missing(header, source)
if bad:
    sys.exit('FAIL 合并键没用到这些字段：' + '、'.join(bad))
total = sum(len(fields(header, n)) for n in STRUCTS)
print('【负对照开始】')
for name in STRUCTS:   # 负对照：给每个结构体加一个字段，必须被点名
    m = re.search(r'\}\s*' + name + r'\s*;', header)
    mutated = header[:m.start()] + ' uint8_t added_probe_field; ' + header[m.start():]
    if missing(mutated, source) != [f'{name}.added_probe_field']:
        sys.exit(f'FAIL 负对照：{name} 加字段没被点名')
print('【负对照结束】')
print(f'PASS 合并键用到全部 {total} 个字段；加字段负对照 {len(STRUCTS)} / {len(STRUCTS)} 变红')
