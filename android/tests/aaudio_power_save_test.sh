#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 宿主单测：AAudio 先低延迟（LOW_LATENCY + EXCLUSIVE，用途恒为 GAME/SONIFICATION）、拒绝时回退省电、缓冲钳位、打开日志。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
. "$repo/android/tools/ndk_toolchain.sh"
ndk=$(s2a_ndk_resolve)
tag=$(s2a_ndk_prebuilt_tag "$ndk")
inc="$ndk/toolchains/llvm/prebuilt/$tag/sysroot/usr/include"
test -f "$inc/aaudio/AAudio.h"
out=$(mktemp -d "${S2A_CONTRIB_TMP:-${S2A_HOST_OUT_ROOT:-${TMPDIR:-/tmp}}}/s2a-aaudio-power-save.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
"${CC:-cc}" -std=c11 -O1 -Wall -Wextra -Werror -UNDEBUG \
    -idirafter "$inc" -I "$repo/android/tests/aaudio_stubs" -I "$repo/android/native" \
    "$repo/android/tests/aaudio_power_save_test.c" \
    "$repo/android/native/aaudio_sink.c" "$repo/android/native/pcm_ring.c" \
    -o "$out/aaudio_power_save_test" -lm -pthread
"$out/aaudio_power_save_test"
