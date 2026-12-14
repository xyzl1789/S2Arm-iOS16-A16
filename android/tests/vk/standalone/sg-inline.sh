#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 门禁间接：android/tests/vk/run.sh 默认档按 standalone/*.sh 通配逐个跑（run.sh 末段 for 循环），单独跑用 run.sh --sg-inline
# 含子组运算的被调函数内联（android/native/nvn/nvn_vk_sg_inline.h）的静态核对：glslc 编合成模块，核对内联与否、调用处数、逐操作码增减、
# 入口外不留子组运算，改写结果过 spirv-val；不认识的形状与没有这类函数的模块保持原样，另有 4 个坏输入。
# 不建设备，不需要 lavapipe / validation。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../../.." && pwd)
[ -z "${1:-}" ] || exit 64
args=(--cc "${CC:-cc}")
if [ -n "${GLSLC:-}" ] && [ -x "$GLSLC" ]; then args+=(--shader-tools "$(dirname "$GLSLC")"); fi
python3 "$repo/android/tests/sg_inline_test.py" "${args[@]}"
