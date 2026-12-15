#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""从仓库根运行，检查 make 展开的真实入口、部署版本及兼容开关，不执行编译。"""
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile


def check_archive_entitlements():
    checker = 'ios/compat16/check_entitlements.py'
    key = 'com.apple.developer.kernel.increased-memory-limit'
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / 'entitlements.plist'
        for fmt in (plistlib.FMT_XML, plistlib.FMT_BINARY):
            for label, entitlements, expected in (
                ('已签', {key: True}, 0),
                ('未签', {}, 1),
                ('关闭', {key: False}, 1),
                ('错误类型', {key: 'true'}, 1),
            ):
                path.write_bytes(plistlib.dumps(entitlements, fmt=fmt))
                result = subprocess.run(
                    [sys.executable, checker, str(path)], capture_output=True, text=True,
                )
                if result.returncode != expected:
                    raise SystemExit(f'归档权限检查失败：{fmt.name}/{label}，退出码 {result.returncode}，{result.stderr.strip()}')
    print('归档权限回读：XML / 二进制格式共 8 项符合预期')


def check(name, args, required, forbidden):
    result = subprocess.run(
        ['make', '-n', *args], capture_output=True, text=True,
        env={**os.environ, 'PYTHONDONTWRITEBYTECODE': '1'},
    )
    if result.returncode:
        raise SystemExit(f'{name} 空跑失败：{result.stderr[-600:]}')
    missing = [key for key in required if key not in result.stdout]
    unexpected = [key for key in forbidden if key in result.stdout]
    if missing or unexpected:
        raise SystemExit(f'{name} 缺少 {missing}，意外出现 {unexpected}')
    print(f'{name} 入口与开关符合预期')


if __name__ == '__main__':
    check_archive_entitlements()
    compat = ['ios', 'S2A_IOS_COMPAT_MIN=16.3', 'S2A_CS=1']
    scene = '"UISceneDelegateClassName":"S2ASceneDelegate"'
    probe = '"UISceneDelegateClassName":"CompatScene"'
    readonly = '-DS2A_READONLY_HOST16=1'
    full = ['-DS2A_FULL_HOST16=1', '-D S2A_FULL_HOST16']
    hosts = ['arm64-apple-ios16.3', 'ios/app.m', 'build/gal/ios16/gal_helpers', '-Wl,-u,_S2A_Init']
    check('完整宿主', [*compat, 'S2A_FULL_HOST16=1'],
          [scene, *hosts, *full, 'build/full16/ios/S2Arm.app'],
          [probe, readonly, 'ios/compat16/Main.m', 'ios/compat16/Probe.m '])
    check('只读宿主', compat,
          [probe, *hosts, readonly, 'ios/compat16/Main.m', 'build/host16/ios/S2Arm.app'],
          [scene, *full])
    check('默认宿主', ['ios'], [scene, 'arm64-apple-ios18.0', 'build/ios/S2Arm.app'],
          [probe, *full, readonly, 'ios/compat16/Main.m'])
    check('检查壳', ['ios16'], [probe, 'ios/compat16/Main.m', 'build/ios16/S2ArmCheck.app'],
          [scene, *full, readonly, 'ios/app.m'])
