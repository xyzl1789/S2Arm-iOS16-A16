#!/usr/bin/env bash
# 宿主单测：android/native/nvn/nvn_vk_pass_dep.h（通道外部依赖只挡片元后，开通道前要不要补到顶点阶段的屏障）。不需要 NDK / 设备 / 外部库。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$repo/build/pass-dep-test"
out=$(mktemp -d "$repo/build/pass-dep-test/run.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
cc -std=c11 -O1 -Wall -Wextra -Werror -I "$repo/android/native/nvn" "$repo/android/tests/nvk_pass_dep_test.c" -o "$out/test"
"$out/test"
