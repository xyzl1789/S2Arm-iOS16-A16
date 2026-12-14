#!/usr/bin/env bash
# 通道外部依赖只挡片元后「此前写」的记账不漏：包装表的写命令都有种类、入口宏都记、后端不绕过包装（静态，含负对照：
#   反证那次的输出由 .py 包在「【负对照开始】」「【负对照结束】」之间）
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
python3 "$repo/android/tests/nvk_pass_dep_wrap_test.py" --neg
