#!/usr/bin/env bash
# 门禁只看：android/native/gfx_plat/nvk_shader* android/native/nvn/nvn_vk_*warm* android/native/direct/* android/tests/nvk_shader_pool_test.* android/tests/warm_fout_cases.inc android/tests/vk/shaders/libpack_warm_fout.frag android/tests/host_link.py
set -euo pipefail
cd "$(dirname "$0")/.."
# 原样转发子进程的输出，同时确认每个反证断言都在门禁识别的标记内。
python3 android/tests/nvk_shader_pool_test.py --warm-fout-mutants | awk '
    { print }
    /^【负对照开始】$/ { if (inside) bad = 1; inside = 1; hit = 0; next }
    /命中断言：FAIL:/ { if (!inside) bad = 1; hit = 1 }
    /^【负对照结束】$/ { if (!inside || !hit) bad = 1; inside = 0; blocks++ }
    END {
        if (bad || inside || !blocks) {
            print "预热变异门禁：负对照缺少断言或成对标记" > "/dev/stderr"
            exit 1
        }
    }
'
