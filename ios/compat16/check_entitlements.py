#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""检查已签名应用的提高内存上限 entitlement。"""
import plistlib
import sys

KEY = 'com.apple.developer.kernel.increased-memory-limit'


def main(path):
    try:
        with open(path, 'rb') as stream:
            entitlements = plistlib.load(stream)
    except (OSError, plistlib.InvalidFileException, ValueError) as exc:
        print(f'无法读取签名 entitlement plist：{exc}', file=sys.stderr)
        return 2
    value = entitlements.get(KEY) if isinstance(entitlements, dict) else None
    if value is not True:
        print(f'签名缺少必需权限 {KEY}=true（读到 {value!r}）', file=sys.stderr)
        return 1
    print(f'签名权限已确认：{KEY}=true')
    return 0


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('用法：check_entitlements.py <entitlements.plist>')
    raise SystemExit(main(sys.argv[1]))
