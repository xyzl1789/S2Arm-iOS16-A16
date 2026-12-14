# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""后台重编一款的 iPhone 着色器库（sgrade_bf.rebuild_background 起）：参数 = 请求文件（私有目录 direct-lib-cache/<号>.request.json）。
「推到 iPhone」遇到包里的库照样能开局的原因（sgrade_bf.BG_REASONS）时不等重编，先推现有的库；这里接着重编进缓存、换进资源包（sgrade_bf.rechain_ios mode=bg），
换上了再起一份作业 install 把变了的文件推进同一台设备（装机类作业一次一个，install 自己排队）。
同一款同一时刻只跑一个（direct-lib-cache/<号>.lock）。测试链（S2A_TEST_CHAIN=1）只重编换库不推：设备归测试链调度，下一局推送带上。
任何异常都静默退出：这次推送已经用包里的库开了局，失败只是下次推送再试。"""
from __future__ import annotations
import json
import os
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))


def main(argv):
    if len(argv) != 1:
        return 2
    import filelock
    import sgrade_bf
    from core import Context
    rp = Path(argv[0])
    req = json.loads(rp.read_text(encoding="utf-8"))
    gid = str(req.get("gameId") or "").upper()
    lock = rp.with_name(f"{gid}.lock")
    try:
        with filelock.held(lock, holder=dict(taskId=f"libbg-{gid}", operation="libRebuild", pid=os.getpid(), startedAt=round(time.time(), 3))):
            c = Context(dict(req, taskId=f"libbg-{gid}", operation="libRebuild"))
            got = sgrade_bf.rechain_ios(c, gid, mode="bg")
            if got not in ("updated", "cached") or not req.get("device") or os.environ.get("S2A_TEST_CHAIN") == "1":
                return 0
            job = f"libbg-{gid}-{int(time.time())}"
            push = rp.with_name(f"{gid}.push.json")
            push.write_text(json.dumps(dict(req, jobId=job, operation="install"), ensure_ascii=False), encoding="utf-8")
            subprocess.run([sys.executable, "-I", "-X", "utf8", "-B", str(Path(__file__).with_name("main.py")), "run", "--request", str(push)],
                           stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except filelock.Busy:
        return 0
    except Exception:   # noqa: BLE001
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
