#!/bin/bash
# Mac 游戏运行时 Dock / Cmd+Tab 图标（#2675）单测：macos/dock_icon.h 离屏出图（macos/tests/t_dock_icon.m，不开窗口）+ front_mac.m 接线。
# 门禁只看：macos/dock_icon.h macos/tests/t_dock_icon.m macos/front_mac.m tests/macos_dock_icon_test.sh
# 门禁覆盖：macos/dock_icon.h macos/tests/t_dock_icon.m tests/macos_dock_icon_test.sh
set -u
H=$(cd "$(dirname "$0")/.." && pwd)
[ "$(uname -s)" = Darwin ] || { echo "跳过：Mac 专用（环境未就绪）"; exit 75; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
clang -fobjc-arc -O1 -Wall -Werror "$H/macos/tests/t_dock_icon.m" -framework AppKit -o "$T/t" || { echo "🔴 t_dock_icon 编不过"; exit 1; }
"$T/t" || exit 1
# 接线：宿主起局设 Dock 图标走 s2a_mac_dock_icon，不再把封面原图直接赋给 applicationIconImage
F="$H/macos/front_mac.m"; fails=0
grep -qF '#import "dock_icon.h"' "$F" && echo "✓ front_mac.m 引入 dock_icon.h" || { echo "✗ front_mac.m 没引入 dock_icon.h"; fails=$((fails + 1)); }
grep -qF 's2a_mac_dock_icon(' "$F" && echo "✓ front_mac.m 用 s2a_mac_dock_icon 出图标" || { echo "✗ front_mac.m 没用 s2a_mac_dock_icon"; fails=$((fails + 1)); }
n=$(grep -c 'applicationIconImage = ' "$F")
[ "$n" = 1 ] && grep -qF 'if (icon) app.applicationIconImage = icon;' "$F" && echo "✓ 只有一处设图标，且用的是成品图标" || { echo "✗ applicationIconImage 赋值 $n 处，或不是成品图标"; fails=$((fails + 1)); }
[ $fails = 0 ] && echo "✓ macos_dock_icon：全过" || { echo "✗ macos_dock_icon：接线不通 $fails"; exit 1; }
