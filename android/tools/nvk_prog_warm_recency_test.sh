#!/bin/sh
# Usage: sh nvk_prog_warm_recency_test.sh CANDIDATE_TREE [LEGACY_TREE]
# Legacy exercises read compatibility via the older production writer only.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)
REPO=${1:-"$ROOT"}
LEGACY=${2:-}
BUILD=$(mktemp -d "${TMPDIR:-/tmp}/nvk-warm-recency.XXXXXX")
trap 'rm -rf "$BUILD"' EXIT HUP INT TERM
CC=${CC:-cc}
compile() {
    tree=$1 name=$2
    native="$tree/android/native"
    set -- -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -pthread
    # Keep O_NOFOLLOW visible when compiling the production writer on Darwin.
    if [ "$(uname -s)" = Darwin ]; then set -- "$@" -D_DARWIN_C_SOURCE; fi
    "$CC" "$@" \
        -I"$native/nvn" -I"$native" -I"$tree/graphics/nvn/replay" \
        -Dclock_gettime=nvk_recency_test_clock_gettime \
        -c "$native/nvn/nvn_vk_prog_warm.c" -o "$BUILD/$name.o"
    # 规范输入编解码（清单载入时按本局翻译器重算身份）与夹具：纹理事实要 NVN 头
    "$CC" "$@" \
        -I"$native/nvn" -I"$native" -I"$tree/graphics/nvn/replay" -I"$tree/graphics/nvn/gfx/nvn/include" \
        "$ROOT/android/tests/nvn_prog_warm_recency_test.c" "$tree/runtime/src/s2a_sha256.c" \
        "$native/direct/input_identity.c" "$native/direct/texture_facts.c" \
        "$BUILD/$name.o" -o "$BUILD/$name"
}
compile "$REPO" candidate
mkdir "$BUILD/fresh"
result=0
"$BUILD/candidate" fresh "$BUILD/fresh" || result=$?
if [ -n "$LEGACY" ]; then
    compile "$LEGACY" legacy
    for scenario in legacy-after legacy-preload; do
        mkdir "$BUILD/$scenario"
        "$BUILD/legacy" seed-legacy "$BUILD/$scenario"
        "$BUILD/candidate" "$scenario" "$BUILD/$scenario" || result=$?
    done
fi
exit "$result"
