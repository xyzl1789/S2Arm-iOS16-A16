#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# 门禁间接：android/tests/vk/run.sh 默认逐个执行 standalone/*.sh，也可用 --feedback-layers 单跑。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../../.." && pwd)
cd "$repo"
out=build/vk-feedback-layers
mkdir -p "$out"
inc=()
for d in android/tests/vkhost build/c883-ndk graphics/nvn graphics/nvn/replay graphics/nvn/gfx/nvn graphics/nvn/gfx/nvn/include android/native android/native/nvn android/native/direct runtime/include; do inc+=("-I$d"); done
cc -std=c11 -O1 -Wall -Wextra -Werror -Wno-unused-parameter -ffunction-sections -fdata-sections \
    -DS2A_ANDROID_VK_BACKEND_NVN_VK=1 "${inc[@]}" android/tests/vk/t_feedback_layers.c \
    -Wl,--gc-sections -lpthread -lm -o "$out/test"
"$out/test"
