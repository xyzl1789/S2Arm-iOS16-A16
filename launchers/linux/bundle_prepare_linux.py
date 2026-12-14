#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Linux 启动器发版预编件（同 launchers/windows/bundle_prepare_win.py 的口径与目录名，去掉 .exe）。Linux 只出安卓包：
只收安卓出包（pack/targets/android/adapter.py → pack/orch/oneclick_win.py --target android）实际调用的工具，iOS / Apple TV 专用件不带。
在 x86_64 Linux 出包机上（要 clang / clang++ / make / cmake / ninja，.NET SDK 由 android/cs/build.sh --prepare-sdk 按钉版引导，
改写器另要 S2A_REWRITER_DEPS 或本树 build/rewriter-deps）：
  python3 launchers/linux/bundle_prepare_linux.py <目标>     → <目标>/Binaries/Prepare/（不许已存在：不混旧件）
出包作业设 S2A_PREBUILT_TOOLS=<目标>/Binaries/Prepare 后各使用方直接用预编件、不现编：
  romfs/romfs_index                     RomFS 索引（pack/orch/stages.py、services/romfs_index.sh）
  dsh_vklib/dsh_vklib + .src_digest + .vkfpv  安卓直连库的 Vulkan 库工具（graphics/tools/direct/vklib/dsh_vklib.py）
  nx_unpack/nx_unpack + .src_digest     解包（oneclick_win.nx_unpack，身份 = nx_unpack_id）
  gamedec/gamedec + .src_digest         游戏自带解码器工具模式（oneclick_win.gamedec，身份 = gamedec_id）
  dsx/libdsx.so                         直连翻译库（dsh_vklib --dsx；graphics/dsx/Makefile 的 linux/libdsx.so）
  codecs/yaz0enc-<哈希>、libyaz0dec_<摘要>、libcrilayla_<摘要>  Yaz0 编 / 解、CRI 解压小库（名字即源码身份，同现编缓存名）
  rewriter/s2a-rewrite + .source        C 改写器（pack/rewriter.py prebuilt_path，.source = 源码指纹）
  prepare.json                          逐文件大小 + sha256（同 Windows / Mac 格式）
不带（安卓路径用不到）：dsh_batch（Metal 出库）、spvc（Metal 出库的 spirv-cross）、astc（Apple TV）、glslang / glsl_es（OpenGL 款苹果离线库；
  安卓 GL 款运行时由系统驱动编，direct_lib.py 安卓分流不出库）、devpush / selfsign / rcodesign（iPhone 推包与签名）。
C# 件是 NativeAOT linux-x64 单文件：玩家机直接执行，不带 .NET 运行时。日志在 <仓库>/build/linux/prepare-logs/。
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "launchers/windows"))
sys.path.insert(0, str(ROOT / "translator"))
sys.path.insert(0, str(ROOT / "tools"))
import bundle_prepare_win as win   # noqa: E402  身份戳 / Vulkan 指纹核对 / 清单写法与 Windows 同一份
from pack.orch import oneclick_win   # noqa: E402
from pool_workers import env_jobs   # noqa: E402  并行路数唯一取法（J / S2A_JOBS，缺省本机核数）
from pack import rewriter   # noqa: E402

LOGS = ROOT / "build/linux/prepare-logs"


def run(args, log, env=None):
    LOGS.mkdir(parents=True, exist_ok=True)
    with open(LOGS / log, "w", encoding="utf-8") as f:
        p = subprocess.run([str(a) for a in args], stdout=f, stderr=subprocess.STDOUT, cwd=ROOT, env=env)
    if p.returncode:
        tail = (LOGS / log).read_text(encoding="utf-8", errors="replace").strip().splitlines()[-5:]
        raise SystemExit(f"【红】{log}：rc={p.returncode}\n" + "\n".join(tail))


def dotnet():
    """钉版 .NET SDK（android/cs/build.sh 与安卓构建同一份：S2A_ANDROID_DOTNET，或按 SHA-512 引导到构建缓存）"""
    p = subprocess.run(["bash", ROOT / "android/cs/build.sh", "--print-dotnet"], capture_output=True, text=True)
    out = p.stdout.strip().splitlines()
    if p.returncode or not out or not os.access(out[-1], os.X_OK):
        raise SystemExit("【红】取不到 .NET SDK（android/cs/build.sh --print-dotnet）：" + (p.stdout + p.stderr).strip()[-400:])
    return out[-1]


def dotnet_publish(dn, project, out, log, aot=True):
    # NativeAOT 单文件（-r linux-x64）。romfs_index 的 PublishAot 写在工程里、不传 -p（同 Windows / Mac：服务层闭包含 netstandard2.0 生成器，全局属性会波及）
    run([dn, "publish", ROOT / project, "-c", "Release", "-nologo", "-r", "linux-x64", "-p:UseSharedCompilation=false",
         *(["-p:PublishAot=true"] if aot else []), "-o", out], log)


def bundle(target):
    tools = Path(target).resolve() / "Binaries/Prepare"
    if tools.exists():
        raise SystemExit(f"【红】{tools} 已存在：换个空目标，不混旧件")
    for k in ("S2A_PREBUILT_TOOLS", "S2A_REWRITER_C", "S2A_REWRITER_BUNDLED", "NXFMT_YAZ0LIB", "NXFMT_YAZ0"):
        os.environ.pop(k, None)   # 编的是本仓库源码的现编件，不许被覆盖变量换成别的
    os.environ["PathMap"] = "%s=/_/" % ROOT   # 发布进包的 .NET 程序集不带出包机路径（同 Windows / Mac）
    dn = dotnet()
    # dsh_vklib 指纹（dsh_vklib.py fp_source）、translator/dmsh_chain.py 都按 DOTNET / PATH 找 SDK：钉成同一份
    os.environ.update(DOTNET=dn, PATH=os.pathsep.join([str(Path(dn).parent), os.environ.get("PATH", "")]),
                      DOTNET_CLI_TELEMETRY_OPTOUT="1", DOTNET_NOLOGO="1")
    stage = ROOT / "build/linux/prepare"
    shutil.rmtree(stage, ignore_errors=True)
    stage.mkdir(parents=True)
    tools.mkdir(parents=True)

    dotnet_publish(dn, "services/romfs_index/romfs_index.csproj", stage / "romfs", "romfs.log", aot=False)
    win.copy_exe(stage / "romfs", tools / "romfs", "romfs_index")

    # Vulkan 库工具：摘要与 VkFp.V 按本仓库源码写下，自报全指纹与源码合算的对不上当场停（同 Windows vklib_stamp）
    import dmsh_chain
    dotnet_publish(dn, "graphics/tools/direct/vklib/S2A.DshVkLib.csproj", stage / "dsh_vklib", "dsh_vklib.log")
    win.copy_exe(stage / "dsh_vklib", tools / "dsh_vklib", "dsh_vklib")
    win.vklib_stamp(tools / "dsh_vklib", tools / "dsh_vklib/dsh_vklib", dmsh_chain.xlate_fp())

    dotnet_publish(dn, "pack/nx_unpack/nx_unpack.csproj", stage / "nx_unpack", "nx_unpack.log")
    win.copy_exe(stage / "nx_unpack", tools / "nx_unpack", "nx_unpack")
    win.stamp(tools / "nx_unpack", oneclick_win.nx_unpack_id())

    dotnet_publish(dn, "pack/gamedec/gamedec.csproj", stage / "gamedec", "gamedec.log")
    win.copy_exe(stage / "gamedec", tools / "gamedec", "gamedec")
    win.stamp(tools / "gamedec", oneclick_win.gamedec_id())

    (tools / "dsx").mkdir()
    built = ROOT / "build/dsx/linux/libdsx.so"
    run(["make", "-s", "-j", str(env_jobs("J", "S2A_JOBS")), "-C", ROOT / "graphics/dsx", f"ROOT={ROOT}", built], "dsx.log")
    shutil.copy2(built, tools / "dsx/libdsx.so")

    # Yaz0 编 / 解、CRI：调使用方自己的现编函数（同一命令行、同一名字），编不出就红（使用方那边是悄悄退回纯 Python / 只写字面量）
    (tools / "codecs").mkdir()
    sys.path.insert(0, str(ROOT / "graphics/widen/scan")); sys.path.insert(0, str(ROOT / "graphics/tools")); sys.path.insert(0, str(ROOT / "graphics/tools/shbake"))
    import ui_lyt, nxfmt, nxsh_extract
    ui_lyt.yaz0_pack(b"prepare encoder" * 8, b"Yaz0" + bytes(12))
    if not ui_lyt._ENC or not os.path.isfile(ui_lyt._ENC):
        raise SystemExit("【红】Yaz0 编码器编不出（graphics/widen/scan/yaz0enc.c，要 clang 或 CC）")
    shutil.copy2(ui_lyt._ENC, tools / "codecs" / ui_lyt.yaz0enc_name())
    lib = nxfmt._compile_lib()
    if not lib:
        raise SystemExit("【红】Yaz0 解码库编不出（graphics/tools/yaz0dec.c，要 cc / clang）")
    shutil.copy2(lib, tools / "codecs" / os.path.basename(lib))
    lib = nxsh_extract.cri_compile()   # 编不出 CalledProcessError / FileNotFoundError 当场红
    shutil.copy2(lib, tools / "codecs" / os.path.basename(lib))

    exe = rewriter.c_path()   # 要 S2A_REWRITER_DEPS（Capstone / LZ4 固定依赖）与 cmake
    (tools / "rewriter").mkdir()
    shutil.copy2(exe, tools / "rewriter/s2a-rewrite")
    (tools / "rewriter/s2a-rewrite.source").write_text(rewriter.source_digest() + "\n", encoding="utf-8")

    files = win.write_manifest(tools)
    shutil.rmtree(stage, ignore_errors=True)
    return tools, files


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 1 or argv[0].startswith("-"):
        raise SystemExit(__doc__)
    tools, files = bundle(argv[0])
    for rel, (size, sha) in files.items():
        print(f"{size}\t{sha}\t{rel}")
    print(f"🟢 预编件 {len(files)} 个文件 → {tools}（清单 prepare.json）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
