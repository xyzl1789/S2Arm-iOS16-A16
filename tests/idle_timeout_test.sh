#!/bin/bash
# 门禁覆盖：tools/idle_timeout.sh
# tools/idle_timeout.sh 单测（11-04 合入运维线）：期望值按规则手写（轮询 1 秒）
#   ① 每秒往盯的文件写、跑 12 秒，无进展上限 6 → 不收，退出码原样（7）；② 10 秒不出声，无进展上限 3 → 124
#   ③ 一直在写但跑 10 秒，硬上限 4 → 124；④ 盯目录：目录里每秒新建文件、跑 12 秒，无进展上限 6 → 不收（0）；⑤ 正常结束 → 0
#   ⑦ 标准输入原样传给命令（不是 /dev/null）；⑥ idle_timeout 自己收到 TERM → 退 143，命令起的子进程也被收掉（列车 trap 只 kill 门禁外层一个进程）
#   12-07 墙钟判据清单第 3 项：正例（①④ 有进展不许收）原「每秒写、无进展线 3 秒」，进程树停 3 秒就被误收 → 改成无进展线 6 秒、写 12 秒（停 5 秒内不误收，
#   跑的时长仍是无进展线的 2 倍，收错照样抓得到）；②⑨⑧ 的「N 秒内」改成判退出码 / 拉开到只防挂死的量级；⑥ 的等待改成轮询到 30 秒
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d "${TMPDIR:-/tmp}/t_idle.XXXXXX"); trap 'rm -rf "$T"' EXIT; bad=0; export IDLE_TIMEOUT_POLL_S=1
chk() { if [ "$2" = "$3" ]; then echo "🟢 $1"; else echo "🔴 $1：期望「$2」→ 真结果「$3」"; bad=1; fi; }
I=$H/tools/idle_timeout.sh
bash $I 6 60 $T/a.log -- bash -c "for i in \$(seq 1 12); do echo x >> $T/a.log; sleep 1; done; exit 7" 2> /dev/null; chk "① 一直有进展（12 秒、上限 6）→ 不收，退出码 7" 7 $?
#   ② 124 只能来自无进展线（硬上限 60 秒，命令自己 10 秒就正常退 0）：退出码已证「被无进展收掉」，不再判秒数
bash $I 3 60 $T/b.log -- sleep 10 2> /dev/null; chk "② 10 秒无进展（上限 3）→ 124（被无进展收掉，不是睡满正常退出）" 124 $?
bash $I 30 4 $T/c.log -- bash -c "for i in \$(seq 1 10); do echo x >> $T/c.log; sleep 1; done" 2> /dev/null; chk "③ 有进展但到硬上限 4 → 124" 124 $?
mkdir -p $T/d; bash $I 6 60 $T/d -- bash -c "for i in \$(seq 1 12); do : > $T/d/f\$i; sleep 1; done" 2> /dev/null; chk "④ 盯目录、目录里不断有新文件（12 秒、上限 6）→ 不收（0）" 0 $?
bash $I 3 60 $T/e.log -- true; chk "⑤ 正常结束 → 0" 0 $?
bash $I 30 60 $T/f.log -- bash -c "sleep 50 & echo \$! > $T/f.kid; wait" 2> /dev/null & ip=$!
for i in $(seq 1 300); do [ -s $T/f.kid ] && break; sleep 0.1; done; kid=$(cat $T/f.kid 2> /dev/null); kill -TERM $ip; wait $ip; r=$?
for i in $(seq 1 300); do kill -0 ${kid:-999999} 2> /dev/null || break; sleep 0.1; done   # 子进程收掉是异步的：轮询到 30 秒（子进程睡 50 秒，没人收就一直在）
chk "⑥ 自己收到 TERM（列车停）→ 退 143、命令的子进程也收掉" "143 收掉" "$r $(kill -0 ${kid:-999999} 2> /dev/null && echo 还在 || echo 收掉)"
echo 存活 | bash $I 3 60 $T/g.log -- bash -c "read x; echo \"\$x\" > $T/g.out"; chk "⑦ 标准输入原样传给命令（remote.sh 靠 ssh 标准输入判本机存活）" 存活 "$(cat $T/g.out 2> /dev/null)"
s0=$SECONDS; IDLE_TIMEOUT_POLL_S=60 bash $I 90 120 $T/h.log -- sleep 1; d=$((SECONDS - s0)); chk "⑨ 命令一结束立刻返回（命令 1 秒、轮询 60 秒也不睡满一轮：< 30 秒）" 是 "$([ $d -lt 30 ] && echo 是 || echo "否:${d}秒")"
# ⑧ 门禁心跳不拖住外层命令替换（11-05：心跳的 sleep 开着门禁的标准输出，$(bash tools/gate.sh) 每份白等至多 GATE_BEAT_S 秒）：
#   临时仓库只有一个秒过的钩子，GATE_BEAT_S=120 → $(…) 在 60 秒内返回（白等就是整整 120 秒）
G=$T/g; mkdir -p $G/tools $G/h; cp $H/tools/gate.sh $G/tools/; (cd $G && git init -q && git config user.email t@t && git config user.name t && echo 'echo 过 → 过' > h/gate.sh && git add -A && git commit -qm a)
s0=$SECONDS; o=$(cd $G && env -u GATE_LAYER -u GATE_TIER GATE_BEAT_S=120 GATE_TIER=full S2A_GATE_CPU_IDLE_MIN=0 bash tools/gate.sh 2>&1); d=$((SECONDS - s0))
chk "⑧ 心跳不拖住 \$(门禁)：GATE_BEAT_S=120 时 60 秒内返回" 是 "$([ $d -lt 60 ] && echo 是 || echo "否:${d}秒")"
[ $bad = 0 ] && echo "idle_timeout 单测全过" || { echo "idle_timeout 单测有红"; exit 1; }
