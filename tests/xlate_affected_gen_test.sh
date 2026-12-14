#!/bin/bash
# 受影响键补扫生成器分块边翻边删（translator/xlate_affected_gen.scan）：假 dsh_cmp 由单测自己扮演，不编 .NET、不读真包：bash tests/xlate_affected_gen_test.sh
# 门禁覆盖：translator/xlate_affected_gen.py
set -u; cd "$(dirname "$0")/.." || exit 1
python3 -B -m unittest tests.xlate_affected_gen_test 2>&1 | tail -3; rc=${PIPESTATUS[0]}
[ "$rc" = 0 ] && echo "xlate_affected_gen 单测全过" || { echo "xlate_affected_gen 单测有不通"; exit 1; }
