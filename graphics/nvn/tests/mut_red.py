# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 变异测试的失败报告：不改代码的那次（正对照 / 关的那档）跑红时，退出信息带上子进程输出里全部【红】行（CHECK 宏打的「【红】 文件:行」），
#   不只截尾——整套输出上百行，失败那条在中段时尾巴里看不到红在哪条用例。
def red_exit(msg, r):
    out, err = r.stdout or '', r.stderr or ''
    reds = [l for l in (out + '\n' + err).splitlines() if '【红】' in l]
    body = '\n'.join(reds) if reds else '（输出里没有【红】行，退出码 %s）' % r.returncode
    raise SystemExit('【红】%s\n%s\n--- 输出末尾 ---\n%s%s' % (msg, body, out[-2000:], err[-1000:]))
