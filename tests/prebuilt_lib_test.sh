#!/bin/bash
# 随 App 分发的预编静态库（libvpx / dav1d，services/prebuilt_lib.sh + launchers/macos/bundle_engine.py bundle_prebuilt_libs）：bash tests/prebuilt_lib_test.sh
# 期望（按规则手写）：
#   ① 发版打包 bundle_prebuilt_libs 往 Binaries/Prepare 放出 vpx / dav1d × ios-arm64 / osx-arm64 四份：库、头文件、build.txt（键 = build.sh --key、lib_sha256 = 库的 sha256），
#      库与发版机缓存里构建出的那份逐字节相同（VP8 现有路径产出不变）
#   ② 玩家出包环境（S2A_PREBUILT_TOOLS 指到这份、PATH 只有系统目录、缓存目录指到空处）：四份 build.sh 都回预编库路径、rc=0，缓存目录没建（没构建）
#   真构建要 macOS + Xcode，缺了退 75（环境未就绪）。玩家侧核对本身（键 / sha256 不符报红、缺库报红、构建键与路径无关）不要 Xcode，由 tests/prebuilt_lib_verify_test.sh 核
# 门禁覆盖：services/prebuilt_lib.sh services/vpx/build.sh services/dav1d/build.sh launchers/macos/bundle_engine.py
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); bad=0; trap 'rm -rf "$T"' EXIT
[ "$(uname -s)" = Darwin ] && command -v xcrun > /dev/null || { echo "prebuilt_lib：发版打包真构建 iOS / macOS 静态库要 macOS + Xcode，本机 $(uname -s) 没跑（环境未就绪）"; exit 75; }
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
PY=${S2A_PYTHON:-python3}
# S2A_DAV1D=1 S2A_VPX=1：预编库清单显式带上 vpx / dav1d——缺省 auto 会按本机探测（tools/av1hw.sh / tools/vp9hw.sh）跳过其一
#   （探测过的机器上清单变空、这份机制单测就红了）；清单随探测的选择由 tests/codec_autodetect_test.sh 管，这里只测机制本身
S2A_DAV1D=1 S2A_VPX=1 "$PY" -B -c "
import sys; sys.path.insert(0, '$H/launchers/macos'); sys.path.insert(0, '$H/pack/jobs')
from pathlib import Path
from bundle_engine import bundle_prebuilt_libs
bundle_prebuilt_libs(Path('$T/pre'))
" > "$T/bundle.log" 2>&1 || { echo "不通 ① bundle_prebuilt_libs 失败：$(tail -3 "$T/bundle.log")"; exit 1; }
for n in vpx dav1d; do for r in ios-arm64 osx-arm64; do
  d=$T/pre/libs/$n/$r; lib=libs2a_$n.a; built=$(bash "$H/services/$n/build.sh" "$r" | tail -1)
  ck "① $n ${r}：库与构建缓存里那份逐字节相同、build.txt 键与 sha256 对" \
    '[ -f "$d/$lib" ] && cmp -s "$d/$lib" "$built" && [ -d "$d/include" ] && grep -qx "key=$(bash "$H/services/$n/build.sh" "$r" --key)" "$d/build.txt" && grep -qx "lib_sha256=$(shasum -a 256 "$d/$lib" | cut -c1-64)" "$d/build.txt"'
  out=$(env -i HOME="$T/home" PATH=/usr/bin:/bin:/usr/sbin:/sbin S2A_PREBUILT_TOOLS="$T/pre" S2A_VPX_CACHE="$T/nocache" S2A_DAV1D_CACHE="$T/nocache" S2A_RUN_ROOT="$T/run" bash "$H/services/$n/build.sh" "$r" 2> "$T/err"); rc=$?
  ck "② $n ${r}：玩家出包环境回预编库、不构建（rc=${rc}）" '[ $rc = 0 ] && [ "$out" = "$d/$lib" ] && [ ! -e "$T/nocache" ] && [ ! -e "$T/run" ]'
done; done
[ $bad = 0 ] && echo "prebuilt_lib 单测全过" || { echo "prebuilt_lib 单测有不通"; exit 1; }
