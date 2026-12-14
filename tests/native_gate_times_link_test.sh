#!/bin/bash
# 原生层门禁耗时表透过软链写（runtime/gate.sh，临时仓库 + 假 make，约 1 秒）：bash tests/native_gate_times_link_test.sh
# 期望（按规则手写）：耗时表路径 S2A_NATIVE_GATE_TIMES 是指向共享那份的软链（门禁槽 HOME 就是这样），共享那份原有「7 old」一行；
#   GATE_ONLY=zz 跑一组（假 make 打「✓ t_zz」、rc 0）→ ① 槽里那个路径仍是软链、仍指向原处 ② 共享那份里既有 old 也有 zz ③ 槽目录里没有多出真文件 / 临时文件
#   ④ 两层软链（槽 → 中转 → 共享）同样写到最终那份；⑤ 软链指向的文件还不存在 → 照建在指向处，软链不动
# 反证：改前的 runtime/gate.sh（mv 到软链本身）① 不通——槽里变成真文件、共享那份没有 zz
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
G=${S2A_NATIVE_GATE_SH:-$H/runtime/gate.sh}
R=$T/repo; mkdir -p "$R/runtime/tests/mk" "$T/bin" "$T/shared" "$T/slot" "$T/mid"; cp "$G" "$R/runtime/gate.sh"; : > "$R/runtime/tests/mk/zz.mk"
# 假 timeout 跳过选项与时长（钩子写法有 timeout -k 15 <秒> make …），只跑 make
printf '#!/bin/bash\necho "✓ t_zz 假组"\n' > "$T/bin/make"; printf '#!/bin/bash\nwhile [ $# -gt 0 ] && [ "$1" != make ]; do shift; done; exec "$@"\n' > "$T/bin/timeout"; chmod +x "$T/bin/make" "$T/bin/timeout"
# 门禁跑本单测时会把派步用的 GATE_SKIP / GATE_CHANGED / GATE_HOOK_ONLY 带进环境（12-03 首次入车退回：GATE_SKIP 里的键在假仓库里不存在 → 钩子 rc=1），先清掉
run() { (cd "$R" && env -u GATE_SKIP -u GATE_CHANGED -u GATE_HOOK_ONLY PATH="$T/bin:$PATH" S2A_CCACHE_BIN=x GATE_ONLY=zz S2A_NATIVE_GATE_TIMES=$1 bash runtime/gate.sh > "$T/out" 2>&1) || { echo "  钩子输出："; sed "s/^/    /" "$T/out"; return 1; }; }
echo "7 old" > "$T/shared/native_gate_times"; ln -s ../shared/native_gate_times "$T/slot/native_gate_times"
run "$T/slot/native_gate_times"; r=$?
ck "门禁本身绿（rc=${r}）" '[ $r = 0 ]'
ck "① 槽里仍是软链、指向原处" '[ -L "$T/slot/native_gate_times" ] && [ "$(readlink "$T/slot/native_gate_times")" = ../shared/native_gate_times ]'
ck "② 共享那份有 old 也有 zz" 'grep -qx "7 old" "$T/shared/native_gate_times" && grep -qE "^[0-9]+ zz$" "$T/shared/native_gate_times"'
ck "③ 槽目录只剩那个软链" '[ "$(ls -A "$T/slot")" = native_gate_times ]'
echo "3 old2" > "$T/shared/t2"; ln -s "$T/shared/t2" "$T/mid/t2"; ln -s ../mid/t2 "$T/slot/t2"
run "$T/slot/t2"
ck "④ 两层软链写到最终那份、两层软链都不动" '[ -L "$T/slot/t2" ] && [ -L "$T/mid/t2" ] && grep -qx "3 old2" "$T/shared/t2" && grep -qE "^[0-9]+ zz$" "$T/shared/t2"'
ln -s ../shared/t3 "$T/slot/t3"; run "$T/slot/t3"
ck "⑤ 指向处原先没有 → 建在指向处、软链不动" '[ -L "$T/slot/t3" ] && [ -f "$T/shared/t3" ] && grep -qE "^[0-9]+ zz$" "$T/shared/t3"'
[ $bad = 0 ] && echo "耗时表透过软链写单测全过"; exit $bad
