#!/usr/bin/env python3
"""APK 的 ZIP 重写（只用 Python 标准库）：通用 App 构建（engine_template.py）把 Gradle 正式构建按条目原样重写一遍，
去掉 APK 签名块与 META-INF 下的签名文件，出只含 ZIP 数据、从没签过名的 APK（发版钥签名见 apk_sign.py sign_file：只在中央目录前
插入签名块、不重排条目，所以对齐要在这里先做好）。条目按原压缩数据搬，不压缩的条目对齐：原生库（.so）16 KB、其余 4 字节。
"""
import hashlib
from pathlib import Path
import re
import struct
import zipfile

SIGNATURE_FILE = re.compile(r'META-INF/([^/]+\.(SF|RSA|DSA|EC)|MANIFEST\.MF)$')


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(4 << 20), b''):
            h.update(block)
    return h.hexdigest()


class ZipOut:
    """只写本地条目 + 中央目录 + 无注释 EOCD；搬运条目时直接复制原压缩数据。"""

    def __init__(self, stream):
        self.f = stream
        self.cd = bytearray()
        self.count = 0

    def _header(self, name, method, crc, csize, usize, dostime, align):
        nb = name.encode('utf-8')
        extra = b''
        if align > 1:
            pad = -(self.f.tell() + 30 + len(nb)) % align
            if 0 < pad < 4:
                pad += align   # 放不下对齐扩展字段头：跳到下一个对齐点
            if pad:
                extra = struct.pack('<HH', 0xd935, pad - 4) + b'\0' * (pad - 4)   # zipalign 的对齐扩展字段
        offset = self.f.tell()
        flags = 0x0800 if any(c > 0x7f for c in nb) else 0
        t, d = dostime
        self.f.write(struct.pack('<IHHHHHIIIHH', 0x04034b50, 20, flags, method, t, d, crc, csize, usize, len(nb), len(extra)) + nb + extra)
        self.cd += struct.pack('<IHHHHHHIIIHHHHHII', 0x02014b50, 20, 20, flags, method, t, d, crc, csize, usize,
                               len(nb), 0, 0, 0, 0, 0, offset) + nb
        self.count += 1

    @staticmethod
    def align_for(name, method):
        if method != zipfile.ZIP_STORED:
            return 1
        return 16384 if name.endswith('.so') else 4

    def copy_raw(self, src, info):
        """src 里的 info 条目原样搬：读本地头算出数据起点，复制 compress_size 字节。"""
        src.seek(info.header_offset)
        head = src.read(30)
        if head[:4] != b'PK\x03\x04':
            raise ValueError(f'{info.filename}: 本地头无效')
        name_len, extra_len = struct.unpack_from('<HH', head, 26)
        src.seek(info.header_offset + 30 + name_len + extra_len)
        dostime = _dos(info.date_time)
        self._header(info.filename, info.compress_type, info.CRC, info.compress_size, info.file_size, dostime,
                     self.align_for(info.filename, info.compress_type))
        left = info.compress_size
        while left:
            block = src.read(min(left, 4 << 20))
            if not block:
                raise ValueError(f'{info.filename}: 数据不完整')
            self.f.write(block)
            left -= len(block)

    def finish(self):
        cd_off = self.f.tell()
        self.f.write(self.cd)
        self.f.write(struct.pack('<IHHHHIIH', 0x06054b50, 0, 0, self.count, self.count, len(self.cd), cd_off, 0))


def _dos(dt):
    y, mo, d, h, mi, s = dt
    return (h << 11) | (mi << 5) | (s // 2), ((max(y, 1980) - 1980) << 9) | (mo << 5) | d


def unsigned_copy(src, out):
    """src（签过或没签过的 APK）→ out：全部条目按原压缩数据搬，去掉 META-INF 签名文件；签名块不在条目里，重写后自然没有。→ out"""
    out = Path(out)
    with open(src, 'rb') as raw, zipfile.ZipFile(src) as z, open(out, 'wb') as stream:
        w = ZipOut(stream)
        for info in z.infolist():
            if not SIGNATURE_FILE.match(info.filename):
                w.copy_raw(raw, info)
        w.finish()
    return out
