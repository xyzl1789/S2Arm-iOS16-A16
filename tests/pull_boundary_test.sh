#!/bin/bash
# 门禁覆盖：graphics/tools/direct/dsh/S2A.Dsh.csproj graphics/tools/direct/dsh/pull/* graphics/tools/direct/dsh/*.cs graphics/tools/direct/dsh/batch/dsh_batch.csproj translator/dmsh_chain.py tests/pull_boundary_test.sh
# 拉取式顶点输入变体 _bp（DshPull）与主翻译器的边界由编译保证、不靠排除名单：约 1 分钟，bash tests/pull_boundary_test.sh
#   原先 Pull.cs 编在主翻译器 S2A.Dsh 里、进翻译器指纹 Xfp：改一次拉取版，一款全部着色器翻译缓存失效（实测 hit 0 / rebuilt 19612，558 秒）。
#   现在 Pull 是独立程序集 pull/S2A.Dsh.Pull.csproj（引用 S2A.Dsh；S2A.Dsh 引用不了它），出库层 Build.cs PullBuild 从 _b.metal 现生成 _bp。
# 期望（按规则手写）：
#   ① 结构：S2A.Dsh.csproj 不引用 pull 工程；pull 工程引用 S2A.Dsh（主程序集里有没有调到 DshPull 由 ② 的编译器判，不靠 grep：注释里提到它不算）
#   ② 编译器守边界：主程序集里临时加一个调 DshPull.Variant 的文件 → S2A.Dsh 编不过（CS0103 / CS0246）；拿掉后编得过（正对照）
#   ③ 指纹：清单不含 dsh/pull/ 下任何文件；改 pull/Pull.cs 一个字节 → Xfp 不变；改 dsh/Dsh.cs 一个字节 → Xfp 变（负对照）
set -u; H=$(cd "$(dirname "$0")/.." && pwd); D=$H/graphics/tools/direct/dsh; bad=0
ck() { if [ "$2" = "$3" ]; then echo "通 $1：期望 $2 → 真结果 $3"; else echo "不通 $1：期望 $2 → 真结果 $3"; bad=1; fi; }
DN=${DOTNET:-$HOME/.dotnet/dotnet}; [ -x "$DN" ] || DN=$(command -v dotnet) || { echo "缺 dotnet（门禁环境未就绪）"; exit 75; }
O=$(mktemp -d); P=$D/zz_pull_probe_$$.cs; trap 'rm -rf "$O" "$P"' EXIT
ck "① S2A.Dsh.csproj 不引用 pull 工程（只看 ProjectReference）" 0 "$(grep -cE '<ProjectReference [^>]*pull/' "$D/S2A.Dsh.csproj")"
ck "① pull 工程引用 S2A.Dsh" 1 "$(grep -c 'ProjectReference Include="../S2A.Dsh.csproj"' "$D/pull/S2A.Dsh.Pull.csproj")"
FS=$(cd "$H/translator" && python3 -c 'import dmsh_chain as d; print("\n".join(d.xfp_files()))')
ck "③ 指纹清单读到了（正对照：含 dsh/Dsh.cs）" 1 "$(grep -c '^graphics/tools/direct/dsh/Dsh\.cs$' <<< "$FS")"
ck "③ 指纹清单不含 dsh/pull/ 下的文件" 0 "$(grep -c '^graphics/tools/direct/dsh/pull/' <<< "$FS")"
echo "【负对照开始】③ 改 Dsh.cs 一个字节指纹必须变；② 主程序集临时调 DshPull 必须编不过"
R=$(cd "$H/translator" && python3 - <<'PY'
import os, dmsh_chain as d
fp0 = d.xlate_fp(); root = d.ROOT
def bumped(rel): return d.xlate_fp(lambda f: open(os.path.join(root, f), 'rb').read() + (b' ' if f == rel else b''))
print('PULL', int(bumped('graphics/tools/direct/dsh/pull/Pull.cs') == fp0))
print('MAIN', int(bumped('graphics/tools/direct/dsh/Dsh.cs') != fp0))
PY
)
ck "③ 改 pull/Pull.cs 一个字节 → Xfp 不变" 1 "$(awk '$1 == "PULL" {print $2}' <<< "$R")"
ck "③ 改 dsh/Dsh.cs 一个字节 → Xfp 变（负对照）" 1 "$(awk '$1 == "MAIN" {print $2}' <<< "$R")"
B() { "$DN" build -c Release "$D/S2A.Dsh.csproj" -o "$O/out" -nodeReuse:false -v q -p:UseSharedCompilation=false > "$O/b.log" 2>&1; echo $?; }
printf 'namespace S2A.Dsh { static class ZzPullProbe { static object X(string m) => DshPull.Variant(m); } }\n' > "$P"
r=$(B); e=$(grep -cE 'error CS(0103|0246)' "$O/b.log")
ck "② 主程序集调 DshPull → 编不过（退出非 0、报 CS0103 / CS0246）" "1 1" "$([ "$r" != 0 ] && echo 1 || echo 0) $([ "$e" -gt 0 ] && echo 1 || echo 0)"
echo "【负对照结束】"
rm -f "$P"; ck "② 拿掉探针后 S2A.Dsh 编得过（正对照）" 0 "$(B)"
[ $bad = 0 ] && echo "pull_boundary：全过" || echo "pull_boundary：有不通"; exit $bad
