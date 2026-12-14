#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""在手机上出包：从 App 收原件的文件描述符，在暂存目录里按原相对路径建软链，再 exec 出包命令。

  fd_exec.py --socket <抽象名> --stage <目录> -- <程序> <参数…>

原件在玩家用系统目录选择器选的目录里（App 用 ContentResolver 打开；guest 按路径读不到）。App 端
（android/app/.../PackSource.java）在抽象命名空间的本地 socket 上等一个连接，发一行 JSON（相对路径表）并用
SCM_RIGHTS 带上同样顺序的描述符。这里把描述符设成可继承、在 <目录>/<相对路径> 建软链指向 /proc/self/fd/<号>，
并设 S2A_SRC_FDS=<号,号,…>：exec 之后整棵 guest 树（oneclick.sh 的 find -L、nx_unpack…）在各自进程里都有同号描述符。
按路径再开这份文件安卓会拒（vivo 12-06 探针：/proc/self/fd 重开与真实路径都 EACCES，描述符直读成功），
所以真正的读走 execve 垫片（android/builder/execld/libs2a_execld.c 末段）：按路径打开 / stat 失败且路径指向这些号时改用描述符本身。
"""
import json
import os
import socket
import sys

MAX_FDS = 253   # 内核 SCM_MAX_FD


def safe_rel(rel):
    """相对路径只许往下：不许绝对路径、空段、. / ..（App 给的是目录里的文件名，防的是错误而不是对手）"""
    parts = rel.split('/')
    if not rel or rel.startswith('/') or any(p in ('', '.', '..') for p in parts):
        raise ValueError(f'原件相对路径不合法：{rel!r}')
    return rel


def receive(name):
    """连 App 的抽象 socket（安卓 / Linux 抽象命名空间），收完 → [(相对路径, 描述符)]"""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        s.connect('\0' + name)
        return read_offer(s)
    finally:
        s.close()


def read_offer(s):
    """从已连上的 socket 收一行 JSON（相对路径表）与 SCM_RIGHTS 描述符，顺序一一对应 → [(相对路径, 描述符)]"""
    data, fds = b'', []
    while not data.endswith(b'\n'):
        chunk, got, _, _ = socket.recv_fds(s, 1 << 16, MAX_FDS)
        fds += got
        if not chunk:
            raise ValueError('App 没发完原件清单就断开了')
        data += chunk
    rels = json.loads(data)
    if not isinstance(rels, list) or len(rels) != len(fds):
        raise ValueError(f'原件清单 {len(rels) if isinstance(rels, list) else "?"} 项、描述符 {len(fds)} 个，对不上')
    return [(safe_rel(r), fd) for r, fd in zip(rels, fds)]


def stage(pairs, top):
    for rel, fd in pairs:
        os.set_inheritable(fd, True)
        link = os.path.join(top, rel)
        os.makedirs(os.path.dirname(link), exist_ok=True)
        os.symlink(f'/proc/self/fd/{fd}', link)


def main(argv):
    if '--' not in argv:
        print('用法：fd_exec.py --socket <名> --stage <目录> -- <程序> <参数…>', file=sys.stderr)
        return 2
    i = argv.index('--')
    opts, cmd = dict(zip(argv[1:i:2], argv[2:i:2])), argv[i + 1:]
    if not cmd or '--socket' not in opts or '--stage' not in opts:
        print('用法：fd_exec.py --socket <名> --stage <目录> -- <程序> <参数…>', file=sys.stderr)
        return 2
    try:
        pairs = receive(opts['--socket'])
        os.makedirs(opts['--stage'], exist_ok=True)
        stage(pairs, opts['--stage'])
    except (OSError, ValueError) as error:
        print(f'【红】从 App 收原件失败：{error}', file=sys.stderr)
        return 1
    os.environ['S2A_SRC_FDS'] = ','.join(str(fd) for _, fd in pairs)
    print(f'原件 {len(pairs)} 份已从 App 收到（原地读，不拷）', flush=True)
    os.execv(cmd[0], cmd)


if __name__ == '__main__':
    sys.exit(main(sys.argv))
