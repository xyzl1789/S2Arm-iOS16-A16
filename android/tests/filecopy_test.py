#!/usr/bin/env python3
"""filecopy.copy_file：内容/权限一致；支持 CoW 的文件系统上写 dst 不会改到 src。
make_pack.write_pack：只读源（0444，RomFS 共享存储）也能出包，且索引哈希等于源内容。"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
from filecopy import copy_file


def main():
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, 'src.bin')
        data = bytes(range(256)) * 4096
        with open(src, 'wb') as f:
            f.write(data)
        os.chmod(src, 0o640)
        dst = os.path.join(tmp, 'sub', 'dst.bin')
        shared = copy_file(src, dst)
        assert open(dst, 'rb').read() == data, 'copy content differs'
        assert (os.stat(dst).st_mode & 0o777) == (os.stat(src).st_mode & 0o777), 'copy mode differs'
        with open(dst, 'r+b') as f:   # 写 dst 不得改到 src（CoW 或普通复制都必须成立）
            f.seek(0)
            f.write(b'\xff' * 16)
        assert open(src, 'rb').read() == data, 'writing dst changed src'
        print(f'filecopy: ok (cow={shared})')
    readonly_source_pack()
    static_game_rows_outlive_shader_changes()
    link_without_clone()
    consume_links_only_raw_inputs()


def link_without_clone():
    """克隆不了的盘（按 Linux 走 FICLONE，Mac 盘上这条 ioctl 必失败 = 手机 f2fs 的情形）：一键出包 --consume（S2A_CONSUME=1）下 link=True 建指向源真实路径的
    绝对软链、返回 True（安卓 App 建不了硬链接）；不带开关 link=True 与缺省一样普通复制（不同 inode、返回 False）。期望手写，不看实现"""
    from unittest.mock import patch
    import filecopy
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, 'romfs.std')
        with open(src, 'wb') as f:
            f.write(b'R' * 65536)
        alias = os.path.join(tmp, 'alias.std')
        os.symlink(src, alias)
        with patch.object(filecopy.sys, 'platform', 'linux'):
            with patch.dict(os.environ, {'S2A_CONSUME': '1'}):
                shared = filecopy.copy_file(alias, os.path.join(tmp, 'pack', 'romfs.std'), link=True)
            with patch.dict(os.environ, {'S2A_CONSUME': ''}):
                plain = filecopy.copy_file(src, os.path.join(tmp, 'pack', 'plain.std'), link=True)
        dst = os.path.join(tmp, 'pack', 'romfs.std')
        assert shared is True and os.readlink(dst) == os.path.realpath(src), f'consume link -> {os.readlink(dst)!r}'
        assert plain is False and not os.path.islink(os.path.join(tmp, 'pack', 'plain.std')), 'without S2A_CONSUME link=True should copy'
        assert not os.path.samefile(src, os.path.join(tmp, 'pack', 'plain.std')), 'copy should be another inode'
        print('filecopy link without clone: ok')


def consume_links_only_raw_inputs():
    """--consume 下 make_pack 只把要进 game.img 的原始大块输入（romfs.std、aoc/）软链进资源包；直连着色器库（direct_library.py 逐个核
    普通文件）、元数据照拷成真文件（模块同理，make_pack 另核模块完整性，这里不造）。期望手写：软链的正好是 romfs.std 与 aoc 那个文件，其余两个是真文件"""
    import struct
    from unittest.mock import patch
    import filecopy
    import make_pack
    with tempfile.TemporaryDirectory() as tmp:
        def put(name, data):
            path = os.path.join(tmp, 'src', name)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'wb') as f:
                f.write(data)
            return path
        nacp = bytearray(0x4000)
        struct.pack_into('<Q', nacp, 0x3038, 0x0100000000010000)
        nacp[0x3060:0x3063] = b'0.1'
        entries = [('ctl/control.nacp', put('control.nacp', bytes(nacp))), ('romfs.std', put('romfs.std', b'R' * 8192)),
                   ('aoc/0100000000011001/a.bin', put('aoc.bin', b'A' * 4096)),
                   ('shaders/vulkan/direct/lib.bin', put('lib.bin', b'S' * 4096))]
        out = os.path.join(tmp, 'pack')
        with patch.object(filecopy.sys, 'platform', 'linux'), patch.dict(os.environ, {'S2A_CONSUME': '1'}):
            make_pack.write_pack(out, entries, False, None)
        linked = sorted(rel for rel, _ in entries if os.path.islink(os.path.join(out, rel)))
        assert linked == ['aoc/0100000000011001/a.bin', 'romfs.std'], f'linked: {linked}'
        for rel, src in entries:
            assert open(os.path.join(out, rel), 'rb').read() == open(src, 'rb').read(), f'{rel} content differs'
        print('make_pack consume links only raw inputs: ok')


def readonly_source_pack():
    import hashlib
    import struct
    import make_pack
    with tempfile.TemporaryDirectory() as tmp:
        nacp_path = os.path.join(tmp, 'control.nacp')
        nacp = bytearray(0x4000)
        struct.pack_into('<Q', nacp, 0x3038, 0x0100000000010000)
        nacp[0x3060:0x3063] = b'0.1'
        with open(nacp_path, 'wb') as f:
            f.write(nacp)
        src = os.path.join(tmp, 'Manifest.txt')
        data = b'romfs shared store entry\n' * 1000
        with open(src, 'wb') as f:
            f.write(data)
        os.chmod(src, 0o444)
        out = os.path.join(tmp, 'pack')
        make_pack.write_pack(out, [('ctl/control.nacp', nacp_path), ('romfs/Manifest.txt', src)], False, None)
        dst = os.path.join(out, 'romfs', 'Manifest.txt')
        assert open(dst, 'rb').read() == data, 'pack content differs'
        index = open(os.path.join(out, 'index.tsv')).read()
        want = f"romfs/Manifest.txt\t{len(data)}\t{hashlib.sha256(data).hexdigest()}\n"
        assert want in index, f'index row missing: {want!r} not in {index!r}'
        print('make_pack read-only source: ok')


def static_game_rows_outlive_shader_changes():
    import hashlib
    from pathlib import Path
    import struct
    from unittest.mock import patch

    import make_pack

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        control = bytearray(0x4000)
        struct.pack_into('<Q', control, 0x3038, 0x0100000000010000)
        (root / 'control.nacp').write_bytes(control)
        game, shader = root / 'game', root / 'shader'
        game.write_bytes(b'game-a')
        shader.write_bytes(b'lib-v1')
        static = [('ctl/control.nacp', root / 'control.nacp'), ('romfs/game', game)]
        entries = static + [('shaders/lib', shader)]
        cache = root / 'cache'
        make_pack.write_pack(root / 'first', entries, static_cache=(cache, static))
        shader.write_bytes(b'lib-v2')

        def track(path, *args, **kwargs):
            if str(path).endswith('/romfs/game') and args == ('rb',):
                raise AssertionError('unchanged game data was hashed again')
            return open(path, *args, **kwargs)

        with patch.object(make_pack, 'open', track, create=True):
            make_pack.write_pack(root / 'warm', entries, static_cache=(cache, static))
        index = (root / 'warm/index.tsv').read_text()
        assert hashlib.sha256(b'game-a').hexdigest() in index
        assert hashlib.sha256(b'lib-v2').hexdigest() in index
        info = game.stat()
        game.write_bytes(b'game-b')
        os.utime(game, ns=(info.st_atime_ns, info.st_mtime_ns))
        make_pack.write_pack(root / 'changed', entries, static_cache=(cache, static))
        changed_index = (root / 'changed/index.tsv').read_text()
        digest = hashlib.sha256(b'game-b').hexdigest()
        assert digest in changed_index
        assert len(list(cache.glob('*.json'))) == 2, 'edited content retained the old cache identity'
        for item in cache.glob('*.json'):
            receipt = item.read_text()
            if digest in receipt:
                item.write_text(receipt.replace(digest, '0' * 64))
        try:
            make_pack.write_pack(root / 'changed', entries, static_cache=(cache, static))
        except ValueError as error:
            assert '缓存回执身份或摘要不符' in str(error)
        else:
            raise AssertionError('corrupt static resource cache was accepted')
        assert (root / 'changed/index.tsv').read_text() == changed_index
        print('make_pack static resource index with changed shaders and input: ok')


if __name__ == '__main__':
    main()
