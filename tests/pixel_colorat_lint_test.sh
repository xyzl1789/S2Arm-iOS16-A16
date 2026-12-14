#!/bin/bash
# 门禁覆盖：launchers/macos/*.swift
# 启动器单测不逐像素读 colorAt 守卫（约 1 秒）：bash tests/pixel_colorat_lint_test.sh
# 11-28 取样：NSBitmapImageRep.colorAt 每个像素新建 NSColor、再 usingColorSpace 转一遍，一次 600×400 扫描 0.5–0.7 秒，
#   自签页布局用例 41% 的时间在这上面。单测读像素一律走 launchers/macos/frontend/Tests/TestPixels（一次画进 RGBA8 缓冲按字节取）。
# 期望（按规则手写）：① launchers/macos 下所有测试目录（路径含 /Tests/）的 .swift 里没有 colorAt(；
#   ② 夹具：测试目录里写 colorAt( 的报 1 行，TestPixels 写法不报，产品源码目录（Sources/）里的不归本检查
set -u; H=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); bad=0
trap 'rm -rf "$T"' EXIT
ck() { if eval "$2"; then echo "通 $1"; else echo "不通 $1"; bad=1; fi; }
scan() { (cd "$1" && grep -rn --include='*.swift' 'colorAt(' launchers/macos 2> /dev/null | grep '/Tests/' || :); }
o=$(scan "$H")
ck "① launchers/macos 测试代码里没有逐像素 colorAt（命中：${o:0:300}）" '[ -z "$o" ]'
mkdir -p "$T/launchers/macos/frontend/Tests/X" "$T/launchers/macos/frontend/Sources/Y"
printf '%s\n' 'let c = rep.colorAt(x: 1, y: 2)?.usingColorSpace(.sRGB)' > "$T/launchers/macos/frontend/Tests/X/Bad.swift"
printf '%s\n' 'let c = TestPixels(rep)![1, 2]' > "$T/launchers/macos/frontend/Tests/X/Good.swift"
printf '%s\n' 'let c = rep.colorAt(x: 1, y: 2)' > "$T/launchers/macos/frontend/Sources/Y/Product.swift"
o=$(scan "$T")
ck "② 夹具：坏写法报 1 行、好写法和产品源码不报（实际：$(echo "$o" | tr '\n' ' ')）" '[ "$(echo "$o" | grep -c .)" = 1 ] && echo "$o" | grep -q "Bad.swift"'
[ $bad = 0 ] && echo "期望 测试代码 0 处逐像素 colorAt → 真结果 0 处（扫 launchers/macos 下 $(cd "$H" && git ls-files 'launchers/macos/*.swift' | grep -c /Tests/) 个测试 .swift）"
exit $bad
