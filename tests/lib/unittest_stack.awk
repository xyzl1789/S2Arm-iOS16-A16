# unittest 输出里每个「ERROR: / FAIL: 用例名」连同调用栈原样留下（tests/pack_jobs_test.sh 收进门禁日志）。
#   unittest 的格式：标题行 →（用例有文档字符串时）说明一行 → 横线 → 调用栈 → 空行 → 下一个用例的等号线，最后一个用例之后是横线再「Ran N tests」。
#   标题后的第一条横线只算正文开始；之后再遇到横线或等号线才算这一份结束
#   （11-29：原先「打印过一行后遇到横线就停」，带文档字符串的用例在说明那行之后就停了，门禁日志只剩标题和说明、没有调用栈）
/^(ERROR|FAIL): / { on = 1; body = 0; print; next }
on && /^-{20,}$/  { if (body) { on = 0; next } body = 1; print; next }
on && /^={20,}$/  { on = 0; next }
on                { print }
