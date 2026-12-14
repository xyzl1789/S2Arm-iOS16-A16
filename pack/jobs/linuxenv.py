# SPDX-License-Identifier: Apache-2.0
"""Linux 启动器「准备这台电脑」的只读检查（Windows 的 winenv.py 那一份的 Linux 版）。

只看宿主，不下载、不安装、不改设置。Linux 只出安卓包：Apple 的 Metal 编译工具只许在 Apple 电脑上用，
所以这里没有 Metal / iOS 壳那几项（iPhone / iPad / Apple TV 包请用 Mac 或 Windows 出）。输出结构同 winenv.py
（schema / ready / checks[]：id、name、status、message、source、code、action、url、blocking），启动器的 EnvironmentReport 照读。

  python3 pack/jobs/linuxenv.py --json --request request.json
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
ZSTD_WANT = "1.5.7"


def _text(value) -> str:
    return str(value)


def _item(id: str, name: str, status: str, message: str, *, source: str, code=None,
          action=None, url=None, blocking=None, detected=None) -> dict:
    return {
        "id": id,
        "name": name,
        "status": status,
        "message": _text(message),
        "source": _text(source),
        "code": code,
        "action": action,
        "url": url,
        "blocking": bool(status != "ok" if blocking is None else blocking),
        "detected": detected,
    }


def _free_bytes(path: Path) -> int:
    probe = path
    while not probe.exists() and probe != probe.parent:
        probe = probe.parent
    try:
        return shutil.disk_usage(probe).free
    except OSError:
        return 0


def _fonts() -> Path | None:
    value = os.environ.get("S2A_FONTS")
    return Path(value) if value else None


def _check(request: dict) -> list[dict]:
    checks: list[dict] = []
    system = platform.system()
    machine = platform.machine()
    checks.append(_item(
        "host", "Linux 64 位宿主",
        "ok" if system == "Linux" and machine in ("x86_64", "amd64") else "mismatch",
        f"{system} / {machine}（随包预编的工具只有 x86_64 Linux 版）",
        source="platform", code=None if system == "Linux" and machine in ("x86_64", "amd64") else "host_mismatch",
        blocking=True))

    good_python = sys.version_info >= (3, 12)
    checks.append(_item(
        "python", "Python", "ok" if good_python else "mismatch",
        f"{platform.python_version()}（要 ≥ 3.12）", source="sys.version", blocking=True))

    fonts = _fonts()
    bfttf = sorted(fonts.glob("*.bfttf")) if fonts and fonts.is_dir() else []
    checks.append(_item(
        "fonts", "共享字体", "ok" if len(bfttf) == 7 else "missing",
        f"{len(bfttf)} 份 .bfttf（要 7 份）", source="S2A_FONTS", blocking=True))

    zstd = shutil.which("zstd")
    version = ""
    if zstd:
        try:
            version = subprocess.run([zstd, "--version"], capture_output=True, text=True, timeout=10).stdout.strip()
        except (OSError, subprocess.TimeoutExpired):
            version = ""
    checks.append(_item(
        "zstd", "zstd 命令行", "ok" if version and re.search(rf"\bv{re.escape(ZSTD_WANT)}\b", version) else "mismatch",
        version or "PATH 上没有 zstd", source="PATH", blocking=False))

    target = Path(request.get("targetDir") or "")
    if target:
        free = _free_bytes(target)
        need = int(request.get("requiredFreeBytes") or 0)
        status = "ok"
        if need and free < need:
            status = "mismatch"
        checks.append(_item(
            "disk", "磁盘空间", status,
            f"可用 {free} 字节" + (f"，需要 {need} 字节" if need else ""),
            source="shutil.disk_usage", code=None if status == "ok" else "disk_full",
            blocking=bool(need and free < need)))
    return checks


def check(request: dict) -> dict:
    checks = _check(request)
    return {"schema": 1, "ready": all(c["status"] == "ok" for c in checks if c["blocking"]), "checks": checks}


def _request(path: str) -> dict:
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    if not isinstance(data, dict) or data.get("schema", 1) != 1:
        raise ValueError("unsupported request schema")
    return data


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--request")
    args = parser.parse_args(argv)
    try:
        request = _request(args.request) if args.request else {}
        report = check(request)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        report = {"schema": 1, "ready": False, "checks": [],
                  "error": {"code": "invalid_request", "message": str(error)}}
        print(json.dumps(report, ensure_ascii=False))
        return 2
    print(json.dumps(report, ensure_ascii=False))
    return 0 if report["ready"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
