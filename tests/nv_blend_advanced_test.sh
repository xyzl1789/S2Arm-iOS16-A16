#!/bin/bash
# NVN 高级混合参照实现自检（graphics/nvn/tests/nv_blend_advanced_ref.py：逐行照 NV_blend_equation_advanced Rev 10 原文转写，给 t_nvn_pblend ⑧ 出期望）：
#   按规范手算的 6 个值，PINLIGHT 原文四个分支与 Cs < 0.5 ? min(Cd, 2Cs) : max(Cd, 2Cs − 1) 在 101×101 格上一致。被测实现（S2AAdvancedBlend.cs → nvn_advblend_gen.inc）
#   由 t_nvn_pblend 与 DirectCompiler.Tests 核
# 门禁只看：graphics/nvn/tests/nv_blend_advanced_ref.py
# 门禁覆盖：graphics/nvn/tests/nv_blend_advanced_ref.py
set -eu
H=$(cd "$(dirname "$0")/.." && pwd)
python3 -I "$H/graphics/nvn/tests/nv_blend_advanced_ref.py" --selftest
