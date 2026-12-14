#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 门禁间接：android/tests/vk/run.sh 默认档按 standalone/*.sh 通配逐个运行，单跑用 --xfb。
# 安卓变换反馈回放（nvn_gpu_xfb_set + rp_draw xfb_prepare）在 lavapipe 上真跑：跨通道 / 换管线 / 跨段续写、Begin 从头写、End 后不捕获、
#   按捕获量画；另核交给驱动的计数槽都绑着捕获缓冲、计数句柄不为空（Adreno 830 原厂驱动两样都会崩，lavapipe 照收，不核抓不住）。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../../.." && pwd)
[ -z "${1:-}" ] || exit 64
exec bash "$repo/android/tests/vk/run_replay_xfb.sh"
