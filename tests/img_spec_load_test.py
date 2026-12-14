#!/usr/bin/env python3
"""pack/img.py 被作业层按文件路径加载（pack/jobs/sgrade_bf.py _img：spec_from_file_location，pack/ 不在模块搜索路径里）时，
std_files 要能找到同目录的 romfs_img、write_map 要能找到同目录的 romfs_image（11-16：裸 import 报 ModuleNotFoundError，资源包是 game.img、要补片上读取着色器的款装机「放进手机」一步失败）。
期望手写：隔离模式（-I，不带脚本目录 / 当前目录）的子进程里照作业层的写法加载 img.py，对一个不是 RomFS 的文件调 std_files → 抛的是 romfs_img 的
RomfsError（说明模块加载到了、开始解析了），不是 ModuleNotFoundError；12-04 同类：安卓出包（pack/targets/android/package.py 同样按文件路径加载）
写 game.imgmap 时 write_map 裸 import romfs_image 报 ModuleNotFoundError，带 romfs.s2aidx 的款出包失败——对一个带合法 romfs.s2aidx 的资源包 + 不是 IMG 的文件调
write_map → 索引解析过了、读 IMG 头时报错（不是 ModuleNotFoundError）。约 0.2 秒，不需要 dotnet"""
import os, struct, subprocess, sys, tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[1]
CODE = r'''
import importlib.util, sys
spec = importlib.util.spec_from_file_location("s2a_pack_img", sys.argv[1])   # 同 pack/jobs/sgrade_bf.py _img
img = importlib.util.module_from_spec(spec); spec.loader.exec_module(img)
for call in (lambda: img.std_files(sys.argv[2], 0), lambda: img.write_map(sys.argv[3], sys.argv[2])):
    try:
        call(); print("没报错")
    except BaseException as e:
        print(type(e).__name__)
'''
with tempfile.TemporaryDirectory(prefix="img spec ") as t:
    junk = Path(t) / "junk.img"; junk.write_bytes(b"\0" * 200)
    pk = Path(t) / "pack"; pk.mkdir()   # 合法 romfs.s2aidx（格式同 tests/romfs_tail_img_test.py s2aidx）：一个 2 字节文件 a
    (pk / "romfs.s2aidx").write_bytes(b"S2ARFS01" + struct.pack("<qi", 1 << 20, 1) + struct.pack("<qqii", 0, 2, 0, 1) + struct.pack("<i", 1) + b"a" + struct.pack("<i", 0))
    (pk / "index.tsv").write_text("")   # 没有覆盖层行
    r = subprocess.run([sys.executable, "-I", "-c", CODE, str(R / "pack/img.py"), str(junk), str(pk)], capture_output=True, text=True, cwd=t)
    got = r.stdout.split() if r.stdout.strip() else [r.stderr.strip()[-300:]]
want = ["RomfsError", "Red"]
ok = got == want
print(("通 " if ok else "不通 ") + f"按文件路径加载 img.py 后 std_files 用得到 romfs_img、write_map 用得到 romfs_image（期望 {want}，真结果 {got}）")
sys.exit(0 if ok else 1)
