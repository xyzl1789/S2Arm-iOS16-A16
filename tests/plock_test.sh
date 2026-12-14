#!/bin/bash
# 门禁覆盖：tools/plock.sh tools/flock_hold.py pack/ipa.sh pack/refresh.sh pack/roots.sh 维护方工具 tools/gc.sh
# 进程锁单测（tools/plock.sh，审计 P1-27：出包锁 / 刷新锁 / 提交锁 / 登记锁收成一把内核文件锁）：约 10 秒，退出 0 = 全过。期望按规则手写：
#   ① 有人持锁时只试一次 → 返回 1；持有者放锁后等待者拿到
#   ② 持有者被 kill -9 → 2 秒内别人拿到（内核随持锁小进程退出放锁，不靠读 pid 判死）
#   ③ 8 个进程同时抢、临界区里「读计数 → 睡 → 写计数 + 1」并记进出：计数正好 8、进出不交叠（原先 mkdir + 判死删锁的窗口会让两个同时进）；
#      各自不设上限地等（「-」），8 个都返回 0
#   ④ 锁路径是旧版 mkdir 锁留下的目录 → 返回 2 并报红，不当「被占」空等
#   ⑤ plock_release 只结束持锁小进程：给一个普通进程的 pid 不杀它
#   ⑦ 负对照（12-05 全仓 mkdir 锁改本锁的缘由）：旧写法「mkdir 锁目录 → 写 pid」在两步之间被杀 = 只剩空目录，旧等锁循环 3 秒内拿不到（判不了死活，永远等）
#   ⑧ 等待上限「-」= 不设上限：持有者放行前等待者一直在等，持有者正常退出后等待者拿到（返回 0）
#   ⑨ 持锁者持锁时起一个后台子进程（sleep 30），随后持锁者退出 / 显式放锁：子进程还活着，等待者拿到时子进程还活着（锁的描述符只在持锁小进程里，
#      调用方 shell 和它起的子进程都不持有）。负对照：在 shell 里 exec 9> 开描述符再 flock，后台子进程继承 9 号，父 shell 退出后只试一次拿不到
#   ①③⑧⑨ 一律判返回码与先后，不判墙钟（12-07：Linux 门禁机整棵进程树停顿一次就超秒数上限，先红后绿；冻结注入复现）
#   ⑩ Windows（uname 为 MINGW / MSYS / CYGWIN，PLOCK_OS 注入）：plock_take 返回 2、报「本平台没有内核文件锁」；本机照常取到
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
source "$H/tools/plock.sh"
L=$T/a.lock
( plock_take "$L" 0 && echo held > "$T/a.state" && sleep 3 && echo done > "$T/a.done" ) & A=$!
for i in $(seq 1 100); do [ -s "$T/a.state" ] && break; sleep 0.05; done
plock_take "$L" 0; r1=$?
# 判返回码与先后，不判墙钟（12-07：原判「等了 ≤ 5 秒」，持有者自己就占 3 秒、轮询 1 秒、秒数取整再吃 1 秒，门禁批内 CPU 配额满时 python 起得慢，
#   Linux 门禁机等了 6 / 7 / 15 秒假红 3 次）。「放锁后才拿到」由先后证：持有者做完临界区才写 a.done、随后退出放锁，拿到时 a.done 必须已在；
#   锁不随持有者退出而放 → 等满 60 秒返回 1
t0=$SECONDS; plock_take "$L" 60; r2=$?; p2=$PLOCK_PID; dt=$((SECONDS - t0)); after=$([ -s "$T/a.done" ] && echo 是 || echo 否); plock_release "$p2"; wait $A
ck "① 持锁中只试一次 → 1（实 ${r1}）；放锁后等待者拿到 → 0（实 ${r2}，等了 ${dt} 秒；拿到时持有者已做完：${after}）" '[ $r1 = 1 ] && [ $r2 = 0 ] && [ $after = 是 ]'
L=$T/b.lock
( plock_take "$L" 0 && echo held > "$T/b.state" && sleep 60 ) & B=$!
for i in $(seq 1 100); do [ -s "$T/b.state" ] && break; sleep 0.05; done
kill -9 $B; wait $B 2> /dev/null
t0=$SECONDS; plock_take "$L" 30; r3=$?; plock_release "$PLOCK_PID"   # 判返回码不判墙钟：锁没随持有者放 → 等满 30 秒返回 1（gate-host 负载 200+ 时 python 起一次就过 2 秒，11-02 无缓存实跑 ④ 同形红）
ck "② 持有者 kill -9 → 别人拿到（实 ${r3}，$((SECONDS - t0)) 秒）" '[ $r3 = 0 ]'
L=$T/c.lock; echo 0 > "$T/count"; : > "$T/trace"
# 不设上限（「-」）：原先各等 30 秒，Linux 门禁机 CPU 被压时 7 个等待者每 0.05 秒起一次 python，排在后面的到点就放弃 → 计数 5 / 6 / 7 假红。
#   互斥由「计数 = 8、进出不交叠、8 个都拿到」证；锁放不掉就卡住，由步时限兜底（不是判据）
for i in $(seq 1 8); do ( PLOCK_POLL_S=0.05 plock_take "$L" - || { echo "rc $i $?" >> "$T/c.rc"; exit 1; }; echo "in $i" >> "$T/trace"; n=$(cat "$T/count"); sleep 0.1; echo $((n + 1)) > "$T/count"; echo "out $i" >> "$T/trace"; plock_release "$PLOCK_PID" ) & done; wait
ov=$(awk '{if ($1 == "in") { if (open) bad = 1; open = 1 } else open = 0} END {print bad + 0}' "$T/trace")
ck "③ 8 个同时抢：计数 = 8（实 $(cat "$T/count")）、临界区不交叠（交叠 ${ov}）、没拿到的 $(cat "$T/c.rc" 2> /dev/null | wc -l | tr -d ' ') 个" '[ "$(cat "$T/count")" = 8 ] && [ "$ov" = 0 ] && [ ! -s "$T/c.rc" ]'
mkdir "$T/d.lock"; t0=$SECONDS; plock_take "$T/d.lock" 30 2> "$T/d.err"; r4=$?   # 「不等」由返回码证：当成被占空等只会到上限返回 1，返回 2 只出在起不了持锁进程那一支
ck "④ 锁路径是目录 → 返回 2、报红、不等（实 ${r4}，$((SECONDS - t0)) 秒）" '[ $r4 = 2 ] && grep -q "【红】" "$T/d.err"'
sleep 30 & S=$!; plock_release $S; kill -0 $S 2> /dev/null; r5=$?; kill $S 2> /dev/null
ck "⑤ plock_release 给普通进程 pid → 不杀（还活着：${r5}）" '[ $r5 = 0 ]'
# Linux 登记边界：真正的 pidfd / poll；故障注入只控制退出时点或模拟内核拒绝，不替代成功路径。
python3 - "$PLOCK_PY" "$T" <<'PY'
import os, pathlib, select, subprocess, sys

helper, tmp = sys.argv[1:]
if hasattr(select, "kqueue"):
    print("略 ⑥ Linux pidfd 登记边界（本机走 kqueue，①–⑤照测）")
    sys.exit(0)
# 本组要求 Linux 内核和权限实际支持 pidfd / poll；不满足则报失败，不把未执行的退出竞态算通过。
try:
    capability_fd = os.pidfd_open(os.getpid())
    try:
        capability_poll = select.poll()
        capability_poll.register(capability_fd, select.POLLIN)
        assert not capability_poll.poll(0)
    finally:
        os.close(capability_fd)
except (AttributeError, OSError) as error:
    sys.exit(f"不通 ⑥ 本机不支持 pidfd / poll，登记边界未测：{error}")
runner = pathlib.Path(tmp) / "registration.py"
runner.write_text('''import errno, os, runpy, select, signal, sys
case, helper, lock, holder = sys.argv[1:]
original = getattr(os, "pidfd_open", None)
if case == "race":
    def open_then_exit(pid):
        fd = original(pid)
        os.kill(pid, signal.SIGKILL)
        p = select.poll()
        p.register(fd, select.POLLIN)
        assert p.poll(5000), "合成持锁者未退出"
        return fd
    os.pidfd_open = open_then_exit
elif case == "missing":
    if hasattr(os, "pidfd_open"):
        del os.pidfd_open
elif case in ("denied", "unsupported"):
    def rejected(pid):
        raise OSError(errno.EPERM if case == "denied" else errno.ENOSYS, case)
    os.pidfd_open = rejected
sys.argv = [helper, lock, holder, "take", "plock_hold"]
runpy.run_path(helper, run_name="__main__")
''')
for case in ("dead", "zombie", "race", "missing", "denied", "unsupported"):
    holder = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)"])
    lock = str(pathlib.Path(tmp) / (case + ".lock"))
    try:
        if case in ("dead", "zombie"):
            holder.kill()
            if case == "dead":
                holder.wait()
            else:
                os.waitid(os.P_PID, holder.pid, os.WEXITED | os.WNOWAIT)
        result = subprocess.run([sys.executable, str(runner), case, helper, lock, str(holder.pid)],
                                capture_output=True, text=True, timeout=10)
        assert result.returncode == 2 and not result.stdout.strip(), (case, result)
        # 失败的守护进程退出后应放锁；不改 inode、不残留持锁小进程。
        probe = subprocess.run([sys.executable, helper, lock, str(os.getpid()), "probe"],
                               capture_output=True, timeout=10)
        assert probe.returncode == 0, (case, probe)
        print(f"通 ⑥ {case} → 2、无成功 PID、锁已释放")
    finally:
        if holder.poll() is None:
            holder.kill()
        holder.wait()
PY
r6=$?; ck "⑥ Linux 登记边界全部通过" '[ $r6 = 0 ]'
echo "【负对照开始】"
mkdir "$T/old.lock"
( until mkdir "$T/old.lock" 2> /dev/null; do p=$(cat "$T/old.lock/pid" 2> /dev/null || true); [ -n "$p" ] && ! kill -0 "$p" 2> /dev/null && rm -rf "$T/old.lock"; sleep 0.2; done; echo got > "$T/old.got" ) & w=$!
sleep 3; kill "$w" 2> /dev/null; wait "$w" 2> /dev/null
ck "⑦ 负对照：旧写法遇到没有 pid 的锁目录，3 秒拿不到（真 $( [ -e "$T/old.got" ] && echo 拿到了 || echo 没拿到)）" '[ ! -e "$T/old.got" ]'
echo "【负对照结束】"
# 持有者等放行信号才退出（原先 sleep 2 + 等待者晚 0.5 秒起、判「等了 ≥ 1 秒」：进程树在这 0.5 秒里停顿，持有者的 2 秒照走完，
#   等待者起来时锁已空 → 等了 0 秒假红，冻结注入复现）。「真在等」由先后证：放行前等待者没返回，放行后拿到时持有者已做完
bash -c "source '$H/tools/plock.sh'; plock_take '$T/c.flock' 0 && echo held > '$T/c.held' && until [ -e '$T/c.go' ]; do sleep 0.1; done && echo done > '$T/c.done'" & h=$!
for i in $(seq 1 600); do [ -s "$T/c.held" ] && break; sleep 0.1; done
( r=$(bash -c "source '$H/tools/plock.sh'; PLOCK_POLL_S=0.2 plock_take '$T/c.flock' -; echo \$?"); echo "$r $([ -s "$T/c.done" ] && echo 是 || echo 否)" > "$T/c.res" ) & wp=$!
sleep 1; early=$([ -s "$T/c.res" ] && echo 是 || echo 否); touch "$T/c.go"; wait "$wp"; wait "$h"; read r8 a8 < "$T/c.res"
ck "⑧ 上限「-」：放行前等待者一直在等（提前返回：${early}），放行后拿到（真 返回 ${r8}，拿到时持有者已做完：${a8}）" '[ $early = 否 ] && [ "$r8" = 0 ] && [ "$a8" = 是 ]'
for how in exit release; do
  # 睡的进程都不连本用例的输出（连着会让「| grep」「$(…)」等它 300 秒）；release 那支 exec 成 sleep，kill $hp 即收
  # 子进程睡 300 秒、等待者不设上限：锁真被子进程攥着时，等待者要等子进程退出才拿到 → 拿到时子进程已退 → 红（判先后，不判秒数；原判「1 秒内拿到」）
  bash -c "source '$H/tools/plock.sh'; plock_take '$T/d-$how.flock' 0 || exit 3; sleep 300 > /dev/null 2>&1 & echo \$! > '$T/d-$how.child'; [ $how = release ] && plock_release \$PLOCK_PID; [ $how = release ] && exec sleep 300 > /dev/null 2>&1; exit 0" & hp=$!
  for i in $(seq 1 600); do [ -s "$T/d-$how.child" ] && break; sleep 0.1; done; [ $how = exit ] && wait "$hp"
  cp=$(cat "$T/d-$how.child" 2> /dev/null)
  r9=$(bash -c "source '$H/tools/plock.sh'; PLOCK_POLL_S=0.1 plock_take '$T/d-$how.flock' -; echo \$?")
  alive=$([ -n "$cp" ] && kill -0 "$cp" 2> /dev/null && echo 活着 || echo 已退)
  ck "⑨ 持锁者起了后台子进程后${how}：等待者拿到（真 返回 ${r9}），拿到时子进程${alive}" '[ "$r9" = 0 ] && [ "$alive" = 活着 ]'
  kill "$cp" "$hp" 2> /dev/null; wait "$hp" 2> /dev/null
done
echo "【负对照开始】"
bash -c "exec 9> '$T/e.flock'; python3 -c 'import fcntl; fcntl.flock(9, fcntl.LOCK_EX)'; sleep 300 > /dev/null 2>&1 & echo \$! > '$T/e.child'; exit 0"
ec=$(cat "$T/e.child" 2> /dev/null); r9n=$(bash -c "source '$H/tools/plock.sh'; plock_take '$T/e.flock' 0; echo \$?"); ealive=$(kill -0 "$ec" 2> /dev/null && echo 活着 || echo 已退)
ck "⑨ 负对照：shell 自己持描述符加 flock，后台子进程继承后父 shell 退出，只试一次拿不到（真 返回 ${r9n}，子进程${ealive}）" '[ "$r9n" = 1 ] && [ "$ealive" = 活着 ]'
kill "$ec" 2> /dev/null
echo "【负对照结束】"
for os_ in MINGW64_NT-10.0-26100 MSYS_NT-10.0 CYGWIN_NT-10.0; do
  o10=$(PLOCK_OS=$os_ bash -c "source '$H/tools/plock.sh'; plock_take '$T/w.flock' 0; echo rc=\$?" 2>&1)
  ck "⑩ Windows（${os_}）：取锁返回 2、报「没有内核文件锁」（真 $(echo "$o10" | tail -1)）" '[[ "$o10" == *"rc=2"* ]] && [[ "$o10" == *"没有内核文件锁"* ]]'
done
o10m=$(bash -c "source '$H/tools/plock.sh'; plock_take '$T/w2.flock' 0; echo rc=\$?; plock_release \$PLOCK_PID" 2>&1)
ck "⑩ 本机（$(uname -s)）照常取到（真 $(echo "$o10m" | grep -o 'rc=[0-9]*')）" '[[ "$o10m" == *"rc=0"* ]] && [[ "$o10m" != *"没有内核文件锁"* ]]'
[ $bad = 0 ] && echo "plock 单测全过" || { echo "plock 单测有不通"; exit 1; }
