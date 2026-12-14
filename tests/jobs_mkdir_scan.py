"""作业层不裸建多级目录（11-29 新候选「游戏库离线」验收）：pack/jobs 产品代码里 X.mkdir(parents=True…) / os.makedirs(…) 一律报，
统一走 core.make_dirs（落在存放位置根下时不把不在的库根建回来）。豁免：core.make_dirs 自己；batch.py / impactor.py / updater.py
（启动器用 python -I 单独跑、导入不了 core，只写私有目录 / 下载缓存，不碰游戏库）。用法：python3 tests/jobs_mkdir_scan.py <根> → 每处一行，rc=命中数>0"""
import ast
import sys
from pathlib import Path

STANDALONE = {"batch.py", "impactor.py", "updater.py"}


def hits(root):
    out = []
    for f in sorted((Path(root) / "pack" / "jobs").glob("*.py")):
        if f.name in STANDALONE:
            continue
        tree = ast.parse(f.read_text(encoding="utf-8"))
        allowed = set()
        if f.name == "core.py":
            for n in ast.walk(tree):
                if isinstance(n, ast.FunctionDef) and n.name == "make_dirs":
                    allowed |= {id(x) for x in ast.walk(n)}
        for n in ast.walk(tree):
            if not isinstance(n, ast.Call) or id(n) in allowed or not isinstance(n.func, ast.Attribute):
                continue
            parents = any(k.arg == "parents" and not (isinstance(k.value, ast.Constant) and k.value.value is False) for k in n.keywords)
            if (n.func.attr == "mkdir" and parents) or (n.func.attr == "makedirs" and isinstance(n.func.value, ast.Name) and n.func.value.id == "os"):
                out.append(f"pack/jobs/{f.name}:{n.lineno}")
    return out


if __name__ == "__main__":
    h = hits(sys.argv[1])
    print("\n".join(h))
    sys.exit(1 if h else 0)
