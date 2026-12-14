#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 门禁间接：android/tests/vk/run.sh 默认档按 standalone/*.sh 通配逐个跑（run.sh 末段 for 循环），单独跑用 run.sh --subgroup-stage
# 子组运算阶段改写（android/native/nvn/nvn_vk_subgroup_stage.h）的静态核对：glslc 编合成模块，按设备 supportedStages
# （Adreno 0x30 / Maleoon 0x20 / 全阶段）核对改写与否、逐操作码增减、Ballot 替换形状、子组内置量，改写结果过 spirv-val；
# 不支持的构造与支持的阶段保持原字节，另有 3 个截断输入。不建设备，不需要 lavapipe / validation。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../../.." && pwd)
[ -z "${1:-}" ] || exit 64
args=(--cc "${CC:-cc}")
if [ -n "${GLSLC:-}" ] && [ -x "$GLSLC" ]; then args+=(--shader-tools "$(dirname "$GLSLC")"); fi
python3 "$repo/android/tests/subgroup_stage_test.py" "${args[@]}"
