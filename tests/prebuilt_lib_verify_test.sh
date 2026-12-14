#!/bin/bash
# 随 App 分发的预编静态库，玩家机器那一侧的核对（services/prebuilt_lib.sh，经 services/vpx/build.sh、services/dav1d/build.sh 调）：bash tests/prebuilt_lib_verify_test.sh
#   不构建、不要 Xcode，任何宿主都跑：预编目录照发版打包（launchers/macos/bundle_engine.py bundle_prebuilt_libs）的布局现做——
#   库是现写的字节，build.txt 的键取 build.sh --key、lib_sha256 取库的 sha256。发版打包真构建出的库能被同一核对接受由 tests/prebuilt_lib_test.sh 核（要 macOS + Xcode）
# 期望（按规则手写）：
#   ② 玩家出包环境（S2A_PREBUILT_TOOLS 指到这份、PATH 只有系统目录、缓存目录指到空处）：vpx / dav1d × ios-arm64 / osx-arm64 四份 build.sh 都回预编库路径、rc=0，缓存目录没建（没构建）
#   ③ build.txt 的键改一位 → rc≠0 且报「构建键」；库改一个字节 → rc≠0 且报「sha256」；预编目录缺 → rc≠0 且报「没有」，都不回落现编
#   ④ 构建键只按内容：引擎换个路径（发版机与玩家机路径不同）键不变
# 门禁覆盖：services/prebuilt_lib.sh services/vpx/build.sh services/dav1d/build.sh
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); bad=0; trap 'rm -rf "$T"' EXIT
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
for n in vpx dav1d; do for r in ios-arm64 osx-arm64; do
  d=$T/pre/libs/$n/$r; lib=libs2a_$n.a; mkdir -p "$d/include"
  for i in $(seq 64); do printf '%s %s 第 %d 行\n' "$n" "$r" "$i"; done > "$d/$lib"
  printf 'key=%s\nversion=0\nsource_sha256=0\nlib_sha256=%s\n' "$(bash "$H/services/$n/build.sh" "$r" --key)" "$(shasum -a 256 "$d/$lib" | cut -c1-64)" > "$d/build.txt"
  out=$(env -i HOME="$T/home" PATH=/usr/bin:/bin:/usr/sbin:/sbin S2A_PREBUILT_TOOLS="$T/pre" S2A_VPX_CACHE="$T/nocache" S2A_DAV1D_CACHE="$T/nocache" S2A_RUN_ROOT="$T/run" bash "$H/services/$n/build.sh" "$r" 2> "$T/err"); rc=$?
  ck "② $n ${r}：玩家出包环境回预编库、不构建（rc=${rc}）" '[ $rc = 0 ] && [ "$out" = "$d/$lib" ] && [ ! -e "$T/nocache" ] && [ ! -e "$T/run" ]'
done; done
run() { env -i HOME="$T/home" PATH=/usr/bin:/bin S2A_PREBUILT_TOOLS="$1" S2A_VPX_CACHE="$T/nocache" S2A_RUN_ROOT="$T/run" bash "$H/services/vpx/build.sh" ios-arm64 > /dev/null 2> "$T/err"; }
cp -R "$T/pre" "$T/k"; f=$T/k/libs/vpx/ios-arm64/build.txt; sed 's/^key=\(.*\)./key=\1x/' "$f" > "$f.new" && mv "$f.new" "$f"
run "$T/k"; rc=$?; ck "③ 键不符报红不现编（rc=${rc}）" '[ $rc != 0 ] && grep -q 构建键 "$T/err" && [ ! -e "$T/nocache" ]'
cp -R "$T/pre" "$T/l"; printf 'x' | dd of="$T/l/libs/vpx/ios-arm64/libs2a_vpx.a" bs=1 seek=100 conv=notrunc 2> /dev/null
run "$T/l"; rc=$?; ck "③ 库被改报红不现编（rc=${rc}）" '[ $rc != 0 ] && grep -q sha256 "$T/err" && [ ! -e "$T/nocache" ]'
mkdir -p "$T/empty"; run "$T/empty"; rc=$?; ck "③ 没有预编库报红不现编（rc=${rc}）" '[ $rc != 0 ] && grep -q 没有 "$T/err" && [ ! -e "$T/nocache" ]'
mkdir -p "$T/其他 路径/services" "$T/其他 路径/tools"; cp -R "$H/services/vpx" "$H/services/dav1d" "$H/services/prebuilt_lib.sh" "$T/其他 路径/services/"; cp "$H/tools/toolchain.env" "$T/其他 路径/tools/"
mkdir -p "$T/其他 路径/android/tools"; cp "$H/android/tools/fetch_source.sh" "$T/其他 路径/android/tools/"
for n in vpx dav1d; do a=$(bash "$H/services/$n/build.sh" ios-arm64 --key); b=$(bash "$T/其他 路径/services/$n/build.sh" ios-arm64 --key)
  ck "④ $n 构建键与引擎路径无关（$a / ${b}）" '[ -n "$a" ] && [ "$a" = "$b" ]'; done
[ $bad = 0 ] && echo "prebuilt_lib_verify 单测全过" || { echo "prebuilt_lib_verify 单测有不通"; exit 1; }
