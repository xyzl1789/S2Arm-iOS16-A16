#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""安卓高级混合 lavapipe 夹具（standalone/adv-blend.sh）的期望值：对 --emit-adv 出的每份 fs_<事实>.spv，用独立参照
graphics/nvn/tests/nv_blend_advanced_ref.py（逐行照规范，不依赖被测实现）算源 (1, 0.5, 0, 0.5)、目标 (0.3, 0.6, 0.15, 0.75) 的结果，写 fs_<事实>.want。
事实：位 0–7 模式、8–9 重叠、10 源已预乘（同 nvk_shader.c adv_blend_fact）。fs_0（不带事实）不写期望。
用法：adv_blend_want.py <目录>"""
import importlib.util, pathlib, sys
ROOT = pathlib.Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("ref", ROOT / "graphics/nvn/tests/nv_blend_advanced_ref.py")
ref = importlib.util.module_from_spec(spec); spec.loader.exec_module(ref)
NAME = {v: k for k, v in ref.MODES.items()}
SRC, DST = [1.0, 0.5, 0.0, 0.5], [0.3, 0.6, 0.15, 0.75]
d = pathlib.Path(sys.argv[1]); n = 0
for spv in sorted(d.glob("fs_*.spv")):
    fact = int(spv.stem[3:], 16)
    if not fact: continue
    r = ref.blend(NAME[fact & 0xff], fact >> 8 & 3, bool(fact >> 10 & 1), SRC, DST)
    (d / (spv.stem + ".want")).write_text(" ".join("%.9g" % x for x in r) + "\n"); n += 1
print("adv-blend 期望：%d 份" % n)
