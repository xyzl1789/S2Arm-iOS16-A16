# The single compile standard for the iOS shader packaging chain: MSL from any source (PC chain / constant patches / in future, the Switch original translated via Ryujinx) → iphoneos metallib.
# Compile parameters are defined only once, here; the chain.metal record in the reflection json is generated from the same parameters, record == actual.
import os
import subprocess

# 配置文件也列出了 16.3，只有调用方显式导出才选择兼容版。GL / Vulkan 共用这组参数。
def compat_requested():
    return (os.environ.get('S2A_IOS_COMPAT_MIN') == '16.3'
            and os.environ.get('S2A_PACK_PLAT', 'ios') == 'ios'
            and os.environ.get('S2A_APPLE_OS', 'ios') == 'ios'
            and os.environ.get('S2A_DIRECT_TARGETS', '') in ('', 'ios'))

IOS16 = compat_requested()
COMPAT_FLAGS = ['-std=metal3.0', '-mios-version-min=16.3', '-fno-fast-math']
IOS_FLAGS = (COMPAT_FLAGS if IOS16 else
             ['-mios-version-min=18.0', '-fmetal-math-mode=relaxed'])
# -fmetal-math-mode=relaxed: keep fast math's reassociation / contraction, but forbid assuming there are no NaN / Inf. The translated shaders reproduce Maxwell's NaN semantics with isnan selects (8337 / 12809 use them),
# and the default fast mode lets each GPU's backend compiler treat them as always false; on the A20 Pro the opening course's odd frames had 727k NaN pixels in the main image (a few dozen with the same AIR on the M4 Pro), which became the black band / black-edged glow
# -fpreserve-invariance: [[invariant]] position outputs only agree across shaders with this flag (as dmsh_build.py's MAC_METAL: a depth pre-pass followed by a less-or-equal G-buffer)
METAL = ['xcrun', '-sdk', 'iphoneos', 'metal', '-c', '-w', *IOS_FLAGS, '-fpreserve-invariance']
METALLIB = ['xcrun', '-sdk', 'iphoneos', 'metallib']
RECORD = ' '.join(METAL) + '; ' + ' '.join(METALLIB)                                # Written into json chain.metal

def compile(msl, air, lib):
    subprocess.run([*METAL, msl, '-o', air], check=True)
    subprocess.run([*METALLIB, air, '-o', lib], check=True)
