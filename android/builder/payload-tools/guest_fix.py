#!/usr/bin/env python3
"""Guest fix-ups after the environment is unpacked (Android has no chroot):

1. absolute symlinks inside the rootfs -> relative, when the target exists in the rootfs
   (the nixport rootfs is full of /usr/bin/... and /etc/... links that are broken without a chroot:
   awk -> /etc/alternatives/awk -> /usr/bin/mawk, the CA certificates, ...)
2. absolute shebangs in the bin dirs -> the rootfs's own interpreters
   (#!/bin/sh resolves to the HOST's toybox sh on Android, which then fails to link against the
   rootfs's libraries; #!/usr/bin/env x resolves through PATH and is fine only when env exists)

Usage: guest_fix.py <rootfs> <tool>
"""
import os
import sys
from pathlib import Path


def fix_symlinks(root: Path) -> int:
    total = 0
    # several passes: a link whose target is itself an (absolute) link only becomes resolvable
    # after the target is relativized, and the walk order is not deterministic
    for _ in range(4):
        n = 0
        for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
            for name in filenames + dirnames:
                p = Path(dirpath) / name
                if not p.is_symlink():
                    continue
                t = os.readlink(p)
                if not t.startswith('/'):
                    continue
                target = root / t.lstrip('/')
                if not target.exists():
                    continue
                rel = os.path.relpath(target, p.parent)
                p.unlink()
                p.symlink_to(rel)
                n += 1
        total += n
        if n == 0:
            break
    return total


def fix_shebangs(root: Path, dirs, skip=()) -> int:
    n = 0
    for d in dirs:
        if not d.is_dir():
            continue
        for p in sorted(d.rglob('*')):
            if not p.is_file() or p.is_symlink() or any(s in p.parents for s in skip):
                continue
            try:
                head = p.open('rb').read(128)
            except OSError:
                continue
            if not head.startswith(b'#!'):
                continue
            line = head.split(b'\n', 1)[0]
            parts = line[2:].strip().split()
            if not parts:
                continue
            interp = parts[0].decode('utf-8', 'replace')
            new = None
            if interp == '/usr/bin/env' and len(parts) > 1:
                cand = root / 'usr/bin' / parts[1].decode('utf-8', 'replace')
                if cand.exists():
                    new = str(cand)
            elif interp.startswith('/'):
                cand = root / interp.lstrip('/')
                if cand.exists():
                    new = str(cand)
            if not new:
                continue
            data = p.read_bytes()
            nl = data.index(b'\n')
            p.write_bytes(b'#!' + new.encode() + data[nl:])
            n += 1
    return n


def main():
    root = Path(sys.argv[1])
    tool = Path(sys.argv[2])
    links = fix_symlinks(root)
    # the S2Arm tree too: its helper scripts (tools/bin/timeout is perl, pack/*.sh are bash,
    # graphics tools are env-python) are exec'd by PATH with absolute shebangs — except
    # runtime/rewriter and graphics/tools/direct/vklib: those dirs are fingerprinted by a sidecar
    # the payload ships (pack/rewriter.py source_digest(); dsh_vklib's .src_digest = the staged
    # tree's dsh_batch.src_digest) — a rewritten shebang would change the bytes behind the
    # fingerprint and strand the prebuilt tool. Every script in both is started through an
    # explicit python (never exec'd by its own shebang), so leaving them is safe.
    shebangs = fix_shebangs(root, [root / 'usr/bin', root / 'usr/sbin', tool / 'bin', tool / 's2a'],
                            skip=(tool / 's2a' / 'runtime' / 'rewriter',
                                  tool / 's2a' / 'graphics' / 'tools' / 'direct' / 'vklib'))
    print(f'guest_fix: {links} symlinks relativized, {shebangs} shebangs rewritten')


if __name__ == '__main__':
    main()
