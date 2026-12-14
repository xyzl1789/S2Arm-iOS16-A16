#!/bin/bash
# 门禁覆盖：tools/nxn_rules.py runtime/fix/match
# nxnative MATCH_CUTS → 我方指纹规则的转换单测（tools/nxn_rules.py，约 1 秒）：bash tests/nxn_rules_test.sh
# 假检出：手写几份 dm/games/<程序号>/patches.py。期望按规则手写：
#   ① 修复类（BINDING 用途 runtime）：名字是先赋值的字符串常量 + 相加，照收；一组带 source nxnative <提交>、match … nxn:<指纹>、多字节改字按小端拆字
#   ② 用途 frame rate / 对方没标用途 / 说明是缩小地址空间 / 放行在线账号验证 / 程序号钉住排除 / called_by 规则 → 不收（各打一行原因）
#   ③ 名字引用了函数调用的结果（不是字面量）→ 整款不收、不执行对方代码
#   ⑤ 界线（维护者 11-29）：绕开账号 / 会员 / 购买 / 授权验证的不收（用途标 account 一类、或说明是授权检查）；只让游戏别死等联机大厅这类服务的，收
#   ④ 真表 runtime/fix/match/01001F5010DFA000.tsv 是由当时的上游生成的：头两行带来源与「社区实测」、一组、source nxnative
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
G=$T/nx/dm/games; mkdir -p "$G"
mk() { mkdir -p "$G/$1"; cat > "$G/$1/patches.py"; }
FP=$(printf 'a%.0s' $(seq 64))
mk 0100000000B10000 <<EOF
fix = 'crash fix'
MATCH_CUTS = {'main': [{'name': fix + ': empty result', 'size': 2672, 'fingerprints': ['$FP'],
  'cuts': [(48, 'bf031af8', '64020014', 'no ref'), (2488, 'f7031f2a1bffff17', 'a8035af8c8b3ffb5', 'null check')]}]}
BINDING = [{'what': fix, 'purpose': 'runtime'}]
EOF
mk 0100000000B20000 <<EOF
MATCH_CUTS = {'main': [{'name': 'sixty', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'x')]}]}
BINDING = [{'what': 'sixty', 'purpose': 'frame rate'}]
EOF
mk 0100000000B30000 <<EOF
MATCH_CUTS = {'main': [{'name': 'nobind', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'x')]},
  {'name': 'heap', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'malloc address region: 60 GB to 4 GB')]},
  {'name': 'login', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'offline allowed')]},
  {'name': 'short', 'called_by': {'size': 16, 'fingerprints': ['$FP'], 'call': 4}, 'cuts': []}]}
BINDING = [{'what': 'heap', 'purpose': 'runtime'}, {'what': 'login', 'purpose': 'runtime'}, {'what': 'short', 'purpose': 'runtime'}]
EOF
mk 0100000000B40000 <<EOF
name = open('$T/executed', 'w').name
MATCH_CUTS = {'main': [{'name': name, 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'x')]}]}
EOF
mk 0100000000B50000 <<EOF
MATCH_CUTS = {'main': [{'name': 'gate', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'x')]}]}
BINDING = [{'what': 'gate', 'purpose': 'account'}]
EOF
mk 0100000000B60000 <<EOF
MATCH_CUTS = {'main': [{'name': 'dlc', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'skip entitlement check for DLC')]}]}
BINDING = [{'what': 'dlc', 'purpose': 'runtime'}]
EOF
mk 0100000000B70000 <<EOF
MATCH_CUTS = {'main': [{'name': 'lobby', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', 'd503201f', 'character select offline: skip lobby state update')]}]}
BINDING = [{'what': 'lobby', 'purpose': 'runtime'}]
EOF
mk 0100726014352000 <<EOF
MATCH_CUTS = {'main': [{'name': 'x', 'size': 16, 'fingerprints': ['$FP'], 'cuts': [(0, '00000000', '11111111', 'x')]}]}
BINDING = [{'what': 'x', 'purpose': 'runtime'}]
EOF
python3 -I "$H/tools/nxn_rules.py" "$T/nx" "$T/out" > "$T/log" 2>&1; rc=$?
R=$T/out/0100000000B10000.tsv
ck "① 修复类照收：一组、source、nxn 指纹、大小 a70、多字节拆成小端字（实：rc ${rc}，$(ls "$T/out" 2>/dev/null | tr '\n' ' ')）" \
  '[ "$rc" = 0 ] && [ "$(grep -c "^group " "$R")" = 1 ] && grep -q "^source nxnative " "$R" && grep -q "^match f1 main a70 nxn:$FP\$" "$R" \
   && grep -q "+30	word	f81a03bf	14000264" "$R" && grep -q "+9b8	word	2a1f03f7	f85a03a8" "$R" && grep -q "+9bc	word	17ffff1b	b5ffb3c8" "$R"'
ck "② 帧率 / 没标用途 / 地址 / 账号验证 / 钉住排除 / called_by 都不收、各有原因，只写出两份（修复 + 大厅兼容）" \
  '[ "$(ls "$T/out" | wc -l | tr -d " ")" = 2 ] && grep -q "用途 frame rate" "$T/log" && grep -q "对方没标用途" "$T/log" && grep -q "缩小地址空间" "$T/log" \
   && grep -q "绕开账号 / 会员 / 购买 / 授权验证" "$T/log" && grep -q "0100726014352000：不引入" "$T/log" && grep -q "called_by" "$T/log"'
ck "③ 名字是函数调用的结果 → 整款不收、对方代码没执行" 'grep -q "0100000000B40000：MATCH_CUTS 读不了" "$T/log" && [ ! -e "$T/executed" ]'
ck "⑤ 界线：用途标 account → 不收；说明是授权（entitlement）检查 → 不收；只跳过联机大厅更新、离线照常能玩 → 收" \
  'grep -q "0100000000B50000：不收「gate」：绕开账号" "$T/log" && grep -q "0100000000B60000：不收「dlc」：绕开账号" "$T/log" && [ -f "$T/out/0100000000B70000.tsv" ]'
F=$H/runtime/fix/match/01001F5010DFA000.tsv
ck "④ 真表：来源头、社区实测、一组 source nxnative、8 行改字" '[ -f "$F" ] && head -1 "$F" | grep -q "nxnative" && head -2 "$F" | grep -q "社区实测" && [ "$(grep -c "^group " "$F")" = 1 ] && grep -q "^source nxnative " "$F" && [ "$(grep -c "^c	" "$F")" = 8 ]'
[ $bad = 0 ] && echo "✓ nxn_rules_test" || { cat "$T/log"; echo "✗ nxn_rules_test"; exit 1; }
