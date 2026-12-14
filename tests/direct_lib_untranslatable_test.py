#!/usr/bin/env python3
"""直连库「离线一支都翻不了」认定（graphics/tools/direct/direct_lib.py all_untranslatable）：认出来就出运行时现编空库、不挡出包（0400DDB020648000 两位玩家
11-22 / 11-29 出包停在「编译着色器库」：几百支每支都在 0x0 读到像头部的数据，dsh_batch 汇总只有 translation failed 一类，末行「[RED] 一个键都没出」）。
认定条件按 Build.cs 收尾汇总行「  [<类别>] <支数>  <原因>」与 LibPack 的「[RED] 一个键都没出」手写夹具，期望手写：
① 只有 translation failed 一类 + 一个键都没出 → (各行支数之和, 支数最多那行的原因)
② 另有别的类别（metal failed：出包机 Metal 编不过）→ None（照旧报红）
③ 没有「一个键都没出」（部分出库，有键出成）→ None
④ 一个键都没出、却没有任何汇总行（失败原因不明）→ None
⑤ 汇总行之外的方括号行（[RED] / [unity] / [直连库]）不算类别
⑥「一个键都没出」和别的核验问题连成一行打出（LibPack 一次报几条）照样认
⑦ Windows 出包机的日志（行尾 \r\n）照样认，原因里不带 \r"""
import os, sys, tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(R / "graphics/tools/direct"))
import direct_lib  # noqa: E402
bad = 0
def ck(name, want, got):
    global bad
    ok = want == got; bad += not ok
    print(f'{"通" if ok else "不通"} {name}：期望 {want!r} → 真结果 {got!r}')

def case(lines):
    with tempfile.NamedTemporaryFile('w', suffix='.log', delete=False, encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n'); p = f.name
    try: return direct_lib.all_untranslatable(p)
    finally: os.unlink(p)

XL = ['  [translation failed]   174  NotSupportedException: Ampere instruction fff at 0x0 (00000000000000000000000000000fff) is not implemented',
      '  [translation failed]   153  NotSupportedException: Ampere instruction 000 at 0x0 (00000000008000000000000000000000) is not implemented',
      '  [translation failed]    85  NotSupportedException: Ampere instruction 03f at 0x0 (0000000000000000000000000000003f) is not implemented']
NOISE = ['[unity] batch u1 (3 keys, 12 KB) 0.4 s failed, building key by key next: x', '[直连库] 核验：', '[RED] 0123456789abcdef: something else']
ck('① 只有翻译失败 + 一个键都没出', (174 + 153 + 85, XL[0].split('  ', 3)[-1].strip()), case(['library stamp: game 0400DDB020648000, inputs 15d7f61b7cd9'] + XL + ['[RED] 一个键都没出']))
ck('② 另有 metal failed', None, case(XL + ['  [metal failed]     2  program_source:1:2: error: x', '[RED] 一个键都没出']))
ck('③ 有键出成（没有「一个键都没出」）', None, case(XL))
ck('④ 一个键都没出、没有汇总行', None, case(['[RED] 一个键都没出']))
ck('⑥ 一个键都没出和别的核验问题连成一行', (412, XL[0].split('  ', 3)[-1].strip()), case(XL + ['[RED] 一个键都没出；Mac 库 0 键、iOS 库 0 键']))
ck('⑦ 行尾 \\r\\n（Windows）', (412, XL[0].split('  ', 3)[-1].strip()), case([l + '\r' for l in XL + ['[RED] 一个键都没出']]))
ck('⑤ 方括号噪声行不算类别', (174 + 153 + 85, XL[0].split('  ', 3)[-1].strip()), case(NOISE + XL + ['[RED] 一个键都没出']))
print(f'{"✓" if not bad else "✗"} direct_lib_untranslatable：7 例，{bad} 例不符')
sys.exit(1 if bad else 0)
