#!/bin/bash
# 门禁覆盖：tests/lib/unittest_stack.awk tests/pack_jobs_test.sh
# pack_jobs_test 收红用例调用栈（11-29：门禁日志只有 ERROR 标题和说明、没有调用栈，make_dirs 那次只能本机复刻定因）。
#   造两个真会红的用例（一个抛异常、一个断言不等，都带文档字符串——unittest 会把说明打在标题下，原写法就停在那里），
#   跑 unittest、过 tests/lib/unittest_stack.awk。期望（手写）：两份都带「Traceback」与各自的异常行、两份的说明都在、不带「Ran N tests」
set -u; cd "$(dirname "$0")/.." || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/pjstack.XXXXXX"); trap 'rm -rf "$T"' EXIT
cat > "$T/test_red.py" <<'PY'
import unittest
def make_dirs(): raise OSError("故意抛的 make_dirs 异常")
class T(unittest.TestCase):
    def test_boom(self):
        """外接盘上的游戏库：说明第一行"""
        make_dirs()
    def test_fail(self):
        """第二个红用例的说明"""
        self.assertEqual(1, 2)
PY
o=$(cd "$T" && python3 -m unittest test_red 2>&1); got=$(awk -f tests/lib/unittest_stack.awk <<< "$o")
fails=0; ck() { if grep -qF -- "$1" <<< "$got"; then [ "$2" = 有 ] && echo "通 $3" || { echo "不通 $3"; fails=$((fails + 1)); }; else [ "$2" = 无 ] && echo "通 $3" || { echo "不通 $3"; fails=$((fails + 1)); }; fi; }
ck "OSError: 故意抛的 make_dirs 异常" 有 "① 抛异常的用例：异常那一行在"
ck "in make_dirs" 有 "② 抛异常的用例：调用栈里有出事的函数"
ck "AssertionError: 1 != 2" 有 "③ 断言不等的用例：断言那一行在"
ck "外接盘上的游戏库：说明第一行" 有 "④ 说明行照留"
ck "Ran 2 tests" 无 "⑤ 不带「Ran N tests」"
[ "$(grep -c '^Traceback' <<< "$got")" = 2 ] && echo "通 ⑥ 两份调用栈都在" || { echo "不通 ⑥ 两份调用栈都在（$(grep -c '^Traceback' <<< "$got") 份）"; fails=$((fails + 1)); }
echo "pack_jobs_stack：$((6 - fails))/6 通过"; exit $((fails > 0))
