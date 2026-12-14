#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 门禁覆盖：graphics/nvn/gfx/nvn/nvn_pass_clears.h graphics/nvn/tests/t_pass_clears.c graphics/nvn/gfx/nvn/nvn_mtl.m
# 开遍时哪些要清的附件单开一遍清（pc_run）与改前 layer_clears + size_clears 两步逐项相同，并核开销承诺与四个负对照（#2303；纯 C，不碰 Metal，约 1 秒）
set -euo pipefail
cd "$(dirname "$0")/.."
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror graphics/nvn/tests/t_pass_clears.c -o "$W/t_pass_clears"
"$W/t_pass_clears"
echo "【负对照开始】"; rc=0; "$W/t_pass_clears" neg || rc=$?; echo "【负对照结束】"
exit $rc
