#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
. "$repo/android/tools/ndk_toolchain.sh"
ndk=$(s2a_ndk_resolve) || { echo 'NDK 29 missing' >&2; exit 2; }
grep -q '^Pkg.Revision = 29\.0\.14206865$' "$ndk/source.properties" || { echo 'NDK 29.0.14206865 required' >&2; exit 2; }
tag=$(s2a_ndk_prebuilt_tag "$ndk") || exit 2
hdr="$ndk/toolchains/llvm/prebuilt/$tag/sysroot/usr/include"
[ -f "$hdr/vulkan/vulkan_core.h" ] || { echo 'NDK 29 Vulkan headers missing' >&2; exit 2; }

# Verify shader sources match wsi_prerot.h rotation formulas for all 3 non-identity orientations.
python3 - "$repo/android/native/nvn/blit_shaders" <<'PY'
import pathlib, sys
root = pathlib.Path(sys.argv[1])
for name in ("easu.frag",):
    text = (root / name).read_text(encoding="utf-8")
    for tok in (
        "if (pc.transform == 2u) frag = vec2(frag.y, pc.uprightSize.y - frag.x);",
        "else if (pc.transform == 4u) frag = pc.uprightSize - frag;",
        "else if (pc.transform == 8u) frag = vec2(pc.uprightSize.x - frag.y, frag.x);",
    ):
        assert tok in text, f"{name}: missing rotation formula {tok}"
print("PASS: shader preTransform parity verified (easu.frag)")
PY

mkdir -p "$repo/build/wsi-prerot-unit"
out=$(mktemp -d "$repo/build/wsi-prerot-unit/run.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
mkdir -p "$out/ndk"
cp -R "$hdr/vulkan" "$out/ndk/"
cp -R "$hdr/vk_video" "$out/ndk/"

cc -std=c11 -Wall -Wextra -Werror -I "$out/ndk" -I "$repo/android/native/nvn" \
   "$repo/android/tests/nvk_wsi_prerot_test.c" -lm -o "$out/test"
"$out/test"

echo '【负对照开始】'
# Negative control 1: revert ROTATE_90 mapping to identity -> must fail on ROTATE_90 corner assertions.
python3 - "$repo/android/native/nvn/wsi_prerot.h" "$out/wsi_prerot.h" <<'PY'
import pathlib, sys
s = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
a = "    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:\n        *ox = py;\n        *oy = logical_h - px;\n        break;"
b = "    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:\n        *ox = px;\n        *oy = py;\n        break;"
assert s.count(a) == 1
pathlib.Path(sys.argv[2]).write_text(s.replace(a, b, 1), encoding="utf-8")
PY
cc -std=c11 -Wall -Wextra -Werror -I "$out/ndk" -I "$out" \
   "$repo/android/tests/nvk_wsi_prerot_test.c" -lm -o "$out/mutant_rot"
if "$out/mutant_rot" > "$out/mutant_rot.log" 2>&1; then
    echo 'FAIL: negative control 1 escaped' >&2; exit 1
fi
if ! grep -q 'FAIL: ROTATE_90 corner TL' "$out/mutant_rot.log"; then
    cat "$out/mutant_rot.log" >&2; exit 1
fi
echo 'PASS: negative control 1 detects reverted ROTATE_90 mapping'

# Negative control 2: revert wsi_prerot_select to always IDENTITY (pre-PR behavior) -> must fail select ROTATE_90.
python3 - "$repo/android/native/nvn/wsi_prerot.h" "$out/wsi_prerot.h" <<'PY'
import pathlib, sys
s = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
a = "    if (want_prerot) return current;"
b = "    (void)want_prerot;"
assert s.count(a) == 1
pathlib.Path(sys.argv[2]).write_text(s.replace(a, b, 1), encoding="utf-8")
PY
cc -std=c11 -Wall -Wextra -Werror -I "$out/ndk" -I "$out" \
   "$repo/android/tests/nvk_wsi_prerot_test.c" -lm -o "$out/mutant_sel"
if "$out/mutant_sel" > "$out/mutant_sel.log" 2>&1; then
    echo 'FAIL: negative control 2 escaped' >&2; exit 1
fi
if ! grep -q 'FAIL: select ROTATE_90 enabled' "$out/mutant_sel.log"; then
    cat "$out/mutant_sel.log" >&2; exit 1
fi
echo 'PASS: negative control 2 detects disabled preTransform selection'
echo '【负对照结束】'
