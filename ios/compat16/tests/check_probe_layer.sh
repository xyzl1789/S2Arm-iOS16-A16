#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# 在真机上运行已签名的 t_probe_layer，要求输入路径指向该测试程序。
set -eu
: "${1:?请指定已签名的画布测试程序}"
output=$("$1" 2>&1) || { printf '%s\n' "$output" >&2; exit 1; }
printf '%s\n' "$output"
case "$output" in
    *'after already presenting this drawable'*)
        echo '画布提交后仍在读取纹理' >&2
        exit 1 ;;
esac
