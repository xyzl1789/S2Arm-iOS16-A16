#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# Direct assertions on the production outer-reroll AST pass (positive controls by interpreting both programs, negative controls unchanged); no GPU or game data.
# 负对照段的输出由 Program.cs 包在「【负对照开始】」「【负对照结束】」之间。
# 门禁只看：tests/outer_reroll/* tests/outer_reroll_test.sh compat/tree/src/Ryujinx.Graphics.Shader/StructuredIr/OuterReroll.cs compat/tree/src/Ryujinx.Graphics.Shader/StructuredIr/StructuredProgram.cs
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
# Resolve the repository's pinned SDK, not whichever SDK the caller's cwd selects.
cd "$ROOT/compat/tree"
dotnet build "$ROOT/tests/outer_reroll/OuterReroll.csproj" -c Release \
  --artifacts-path "$OUT/dotnet" -o "$OUT/tool" \
  -p:UseSharedCompilation=false -m:1 -v minimal
dotnet "$OUT/tool/dsh_cmp.dll"
