#!/bin/bash
# 原生层门禁每组核秒账（runtime/gate.sh ledger，临时仓库 + 假 make，约 3 秒）：bash tests/native_gate_cpu_ledger_test.sh
# 期望（按规则手写，不跑被测实现推算）：GATE_ONLY="burn nap" 两组，假 make 让 burn 组吃满约 0.5 核秒、nap 组只睡 1 秒不吃 CPU；
#   耗时表 S2A_NATIVE_GATE_TIMES 是指向共享那份的软链（门禁槽就是这样）→ 账本落在共享那份旁边 <耗时表>.cpu.tsv：
#   ① 账本两行（每组一行），6 列：时刻 / 提交 / 组 / 墙钟秒 / 核秒 / 退出码
#   ② 提交列 = 临时仓库 HEAD 的 10 位短号 ③ burn 核秒 ≥ 0.4（假 make 吃到 0.5 才退）④ nap 墙钟 ≥ 1、核秒 < 0.3（睡眠不算核秒：核秒不是墙钟）
#   ⑤ 两组退出码都是 0 ⑥ 再跑一次 → 追加成 4 行（不覆盖）⑦ 槽里的软链不动、槽目录没有多出真文件
# 反证：改前的 runtime/gate.sh 没有账本，① 不通
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
G=${S2A_NATIVE_GATE_SH:-$H/runtime/gate.sh}
R=$T/repo; mkdir -p "$R/runtime/tests/mk" "$T/bin" "$T/shared" "$T/slot"; cp "$G" "$R/runtime/gate.sh"; : > "$R/runtime/tests/mk/burn.mk"; : > "$R/runtime/tests/mk/nap.mk"
git -C "$R" init -q && git -C "$R" -c user.name=t -c user.email=t@t add -A && git -C "$R" -c user.name=t -c user.email=t@t commit -qm t
HEAD10=$(git -C "$R" rev-parse --short=10 HEAD)
# 假 make：native-test-burn 吃 CPU 到 0.5 核秒；native-test-nap 睡 1 秒。假 timeout 跳过选项与时长，只跑 make
cat > "$T/bin/make" <<'EOF'
#!/bin/bash
for a in "$@"; do case $a in
  native-test-burn) python3 -c 'import time
while time.process_time() < 0.5: pass'; echo "✓ t_burn 假组"; exit 0;;
  native-test-nap) sleep 1; echo "✓ t_nap 假组"; exit 0;;
esac; done
exit 0
EOF
printf '#!/bin/bash\nwhile [ $# -gt 0 ] && [ "$1" != make ]; do shift; done; exec "$@"\n' > "$T/bin/timeout"; chmod +x "$T/bin/make" "$T/bin/timeout"
# 门禁跑本单测时会把派步用的 GATE_SKIP / GATE_CHANGED / GATE_HOOK_ONLY / S2A_NATIVE_GATE_CPU 带进环境，先清掉
run() { (cd "$R" && env -u GATE_SKIP -u GATE_CHANGED -u GATE_HOOK_ONLY -u S2A_NATIVE_GATE_CPU PATH="$T/bin:$PATH" S2A_CCACHE_BIN=x GATE_ONLY="burn nap" \
  S2A_NATIVE_GATE_TIMES="$T/slot/native_gate_times" bash runtime/gate.sh > "$T/out" 2>&1) || { echo "  钩子输出："; sed "s/^/    /" "$T/out"; return 1; }; }
ln -s ../shared/native_gate_times "$T/slot/native_gate_times"
run; r=$?; L=$T/shared/native_gate_times.cpu.tsv
ck "门禁本身绿（rc=${r}）" '[ $r = 0 ]'
ck "① 账本两行、每行 6 列" '[ -f "$L" ] && [ "$(wc -l < "$L" | tr -d " ")" = 2 ] && awk -F "\t" "NF != 6 { exit 1 }" "$L"'
ck "② 提交列 = HEAD 短号 $HEAD10" '[ -f "$L" ] && awk -F "\t" -v h="$HEAD10" "\$2 != h { exit 1 }" "$L"'
ck "③ burn 核秒 ≥ 0.4（$(awk -F '\t' '$3 == "burn" { print $5 }' "$L" 2> /dev/null)）" 'awk -F "\t" "\$3 == \"burn\" { f = 1; if (\$5 < 0.4) exit 1 } END { exit !f }" "$L"'
ck "④ nap 墙钟 ≥ 1、核秒 < 0.3（$(awk -F '\t' '$3 == "nap" { print $4 " 秒 / " $5 " 核秒" }' "$L" 2> /dev/null)）" 'awk -F "\t" "\$3 == \"nap\" { f = 1; if (\$4 < 1 || \$5 >= 0.3) exit 1 } END { exit !f }" "$L"'
ck "⑤ 两组退出码 0" 'awk -F "\t" "\$6 != 0 { exit 1 }" "$L"'
run; ck "⑥ 再跑一次追加成 4 行" '[ "$(wc -l < "$L" | tr -d " ")" = 4 ]'
ck "⑦ 槽里软链不动、没多出真文件" '[ -L "$T/slot/native_gate_times" ] && [ "$(ls -A "$T/slot")" = native_gate_times ]'
[ $bad = 0 ] && echo "每组核秒账单测全过"; exit $bad
