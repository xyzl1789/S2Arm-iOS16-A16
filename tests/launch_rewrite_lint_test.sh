#!/bin/bash
# 起局 / 开发脚本不许自带一套改写（11-28：runtime/run_mac.sh 原先在局目录里只改 exefs 的 main / sdk / subsdk，漏了 romfs 里的 NRO、宽屏、社区补丁、
#   帧率表等，开发局和玩家出包的产物不一样，A/B 结论站不住）。改写只有出包改写阶段一份：pack/stage_rewrite.sh（Mac / iOS / 安卓出包），
#   Windows 出包在 pack/orch/stages.py，启动器「只换改写产物」在 pack/jobs/rewrite_refresh.py；起局要改写就调 pack/stage_rewrite.sh。
# 门禁覆盖：runtime/*.sh tools/*.sh tools/*.py runtime/run_mac.sh
# 判据：runtime/ 与 tools/ 顶层的 .sh / .py 的代码部分（每行 # 之前）里不出现直接取 / 调改写器的写法（pack/rewriter.py c-path、runtime/rewriter/nro_to_nso.py）。
#   负对照：合成一份带「REW=$(python3 pack/rewriter.py c-path)」的脚本，扫描必须报出它（扫描本身没失灵）
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
PAT='rewriter\.py"?[[:space:]]+c-path|nro_to_nso\.py'
scan() { local f; for f in "$@"; do [ -f "$f" ] && sed 's/#.*//' "$f" | grep -qE "$PAT" && echo "$f"; done; }   # 只看每行 # 之前的代码，注释里提到不算
hits=$(cd "$H" && scan runtime/*.sh tools/*.sh tools/*.py)
n=$(cd "$H" && ls runtime/*.sh tools/*.sh tools/*.py 2> /dev/null | wc -l | tr -d ' ')
if [ -n "$hits" ]; then echo "不通 起局 / 开发脚本里直接调改写器（改调 pack/stage_rewrite.sh）：$(echo $hits)"; bad=1
else echo "通 runtime/ 与 tools/ 顶层脚本 ${n} 份，直接调改写器的 0 份"; fi
echo "【负对照开始】"
printf '#!/bin/bash\nREW=$(python3 "$R/pack/rewriter.py" c-path)\n' > "$T/fake_run.sh"
if [ "$(scan "$T/fake_run.sh")" = "$T/fake_run.sh" ]; then echo "通 负对照：合成的自带改写脚本被报出"; else echo "不通 负对照：合成的自带改写脚本没被报出（扫描失灵）"; bad=1; fi
echo "【负对照结束】"
[ $bad = 0 ] && echo "✓ launch_rewrite_lint_test" || echo "✗ launch_rewrite_lint_test"
exit $bad
