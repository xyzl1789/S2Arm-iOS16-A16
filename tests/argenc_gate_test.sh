#!/bin/bash
# 门禁覆盖：graphics/nvn/gfx/nvn/*.m graphics/nvn/gfx/nvn/*.inc tests/argenc_gate_test.sh
# 宿主图形层只在诊断开关 S2A_ARGCHECK=1 下才问 Metal 要参数块长度（[fn newArgumentEncoderWithBufferIndex:]）。
#   为什么：这个调用要函数反射，Metal 编译服务被系统杀掉 / 函数没带反射时 Metal 断言「bufferIndex 0 does not identify an argument buffer」整局退出
#   （10-30 本机五款普查：shader_args_init 改成按反射算；11-28 D-KY7X iPadOS 18 Metal 3 路径：采样模拟变体在后台队列编好后照旧问 Metal，同一断言）。
#   判法：graphics/nvn/gfx/nvn 下每一处调用（注释行除外）要么在 fn_arg_len 里，要么同一行 / 上一行带 argcheck_on()（只在开关下问）。
#   期望按规则手写：改前有 6 处不带开关（采样模拟变体 2、计算核 1、补齐顶点 2、几何 1），本单测必红。
set -u
H=$(cd "$(dirname "$0")/.." && pwd)
python3 - "$H" <<'PY'
import glob, os, re, sys
h = sys.argv[1]; bad = []; n = 0
for p in sorted(glob.glob(os.path.join(h, "graphics/nvn/gfx/nvn/*.m")) + glob.glob(os.path.join(h, "graphics/nvn/gfx/nvn/*.inc"))):
    lines = open(p, encoding="utf-8", errors="replace").read().split("\n")
    for i, l in enumerate(lines):
        if "newArgumentEncoderWithBufferIndex" not in l or l.lstrip().startswith("//"): continue
        code = l.split("//", 1)[0]
        if "newArgumentEncoderWithBufferIndex" not in code: continue
        n += 1
        gated = "static NSUInteger fn_arg_len(" in code or "argcheck_on()" in code or (i and "argcheck_on()" in lines[i - 1].split("//", 1)[0])
        if not gated: bad.append(f"{os.path.relpath(p, h)}:{i + 1}")
if bad:
    print("✗ argenc_gate：这些地方不带 S2A_ARGCHECK 开关就问 Metal 要参数块长度（改用 fn_arg_len）：" + "、".join(bad)); sys.exit(1)
print(f"✓ argenc_gate：{n} 处调用都在 S2A_ARGCHECK 开关后（含 fn_arg_len 本身）")
PY
