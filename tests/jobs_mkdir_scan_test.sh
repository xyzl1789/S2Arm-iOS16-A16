#!/bin/bash
# 门禁覆盖：pack/jobs/*.py
# 作业层不裸建多级目录守卫（约 1 秒）：bash tests/jobs_mkdir_scan_test.sh
# 11-29 新候选「游戏库离线」验收：游戏库在作业中途被挪走，解引擎时 mkdir(parents=True) 把整个库根建回了原处，启动器判成「库在」。
#   作业层建目录一律走 core.make_dirs（落在存放位置根下：根不在就报 library_offline，不替玩家建库根）。
# 期望（按规则手写）：① pack/jobs 产品代码里 0 处裸 mkdir(parents=True) / os.makedirs（豁免见 tests/jobs_mkdir_scan.py）；
#   ② 夹具：写 x.mkdir(parents=True, exist_ok=True) 和 os.makedirs(p) 各报 1 行，make_dirs(x)、x.mkdir() 不报，tests/ 下的不归本检查
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); bad=0
trap 'rm -rf "$T"' EXIT
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
o=$(python3 "$H/tests/jobs_mkdir_scan.py" "$H")
ck "① pack/jobs 产品代码 0 处裸建多级目录（命中：${o:0:300}）" '[ -z "$o" ]'
mkdir -p "$T/pack/jobs/tests"
printf '%s\n' 'import os' 'from core import make_dirs' 'def f(x, p):' '    x.mkdir(parents=True, exist_ok=True)' '    os.makedirs(p)' '    make_dirs(x)' '    x.mkdir()' > "$T/pack/jobs/bad.py"
printf '%s\n' 'def g(x):' '    x.mkdir(parents=True)' > "$T/pack/jobs/tests/test_x.py"
o=$(python3 "$H/tests/jobs_mkdir_scan.py" "$T")
ck "② 夹具：两处裸写法各报 1 行、make_dirs 和单级 mkdir 不报、tests/ 不扫（实际：$(echo "$o" | tr '\n' ' ')）" '[ "$o" = "$(printf "pack/jobs/bad.py:4\npack/jobs/bad.py:5")" ]'
[ $bad = 0 ] && echo "期望 作业层 0 处裸建多级目录 → 真结果 0 处（扫 pack/jobs 下 $(ls "$H"/pack/jobs/*.py | wc -l | tr -d ' ') 个 .py，豁免 3 个单独运行的脚本）"
exit $bad
