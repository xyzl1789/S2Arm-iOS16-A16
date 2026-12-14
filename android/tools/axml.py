#!/usr/bin/env python3
"""编译后 AndroidManifest.xml（二进制 XML，AXML）的读取，只用标准库。

  axml.py dump <apk | AndroidManifest.xml>    打印包名 / versionCode / versionName / label / debuggable
"""
import struct
import sys
import zipfile

RES_STRING_POOL = 0x0001
RES_XML = 0x0003
RES_XML_START_ELEMENT = 0x0102
UTF8_FLAG = 1 << 8
T_REFERENCE, T_STRING, T_INT_DEC, T_INT_HEX, T_BOOL = 0x01, 0x03, 0x10, 0x11, 0x12
ANDROID_NS = 'http://schemas.android.com/apk/res/android'
NO_INDEX = 0xffffffff


class AxmlError(ValueError):
    pass


def _decode_len8(data, at):
    n = data[at]
    if n & 0x80:
        return ((n & 0x7f) << 8) | data[at + 1], at + 2
    return n, at + 1


def _decode_len16(data, at):
    n = struct.unpack_from('<H', data, at)[0]
    if n & 0x8000:
        return ((n & 0x7fff) << 16) | struct.unpack_from('<H', data, at + 2)[0], at + 4
    return n, at + 2


def parse_pool(chunk, allow_styles=False):
    """(字符串列表, 是否 UTF-8)。清单的字符串池不带样式；allow_styles 放行带样式的池（只读）。"""
    _, header_size, _, count, styles, flags, strings_start, _ = struct.unpack_from('<HHIIIIII', chunk, 0)
    if styles and not allow_styles:
        raise AxmlError('清单字符串池带样式')
    utf8 = bool(flags & UTF8_FLAG)
    offsets = struct.unpack_from(f'<{count}I', chunk, header_size)
    out = []
    for off in offsets:
        at = strings_start + off
        if utf8:
            _, at = _decode_len8(chunk, at)          # UTF-16 长度
            n, at = _decode_len8(chunk, at)          # 字节数
            out.append(chunk[at:at + n].decode('utf-8'))
        else:
            n, at = _decode_len16(chunk, at)
            out.append(chunk[at:at + 2 * n].decode('utf-16-le'))
    return out, utf8


class Manifest:
    """读清单：strings 是字符串池；get(tag, name) 取第一个 <tag> 元素上某属性的值。"""

    def __init__(self, data):
        if len(data) < 8:
            raise AxmlError('清单太短')
        kind, header_size, size = struct.unpack_from('<HHI', data, 0)
        if kind != RES_XML or size != len(data):
            raise AxmlError('不是二进制清单')
        at = header_size
        kind, _, pool_size = struct.unpack_from('<HHI', data, at)
        if kind != RES_STRING_POOL:
            raise AxmlError('清单缺字符串池')
        self.strings, self.utf8 = parse_pool(data[at:at + pool_size])
        self.head = data[:header_size]
        self.rest = bytes(data[at + pool_size:])   # 资源映射 + 节点

    def _elements(self):
        at = 0
        while at < len(self.rest):
            kind, header_size, size = struct.unpack_from('<HHI', self.rest, at)
            if size < 8 or at + size > len(self.rest):
                raise AxmlError('清单节点越界')
            if kind == RES_XML_START_ELEMENT:
                ext = at + header_size
                _, name, attr_start, attr_size, attr_count = struct.unpack_from('<IIHHH', self.rest, ext)
                yield self.strings[name], [ext + attr_start + i * attr_size for i in range(attr_count)]
            at += size

    def _attr(self, pos):
        ns, name, raw, _, _, dtype, value = struct.unpack_from('<IIIHBBI', self.rest, pos)
        return (self.strings[ns] if ns != NO_INDEX else None), self.strings[name], raw, dtype, value

    def find(self, tag, name, android=True):
        """第一个 <tag> 元素上的 name 属性位置；没有返回 None。"""
        for t, attrs in self._elements():
            if t != tag:
                continue
            for pos in attrs:
                ns, n, *_ = self._attr(pos)
                if n == name and (ns == ANDROID_NS) == android:
                    return pos
            return None
        return None

    def get(self, tag, name, android=True):
        pos = self.find(tag, name, android)
        if pos is None:
            return None
        _, _, raw, dtype, value = self._attr(pos)
        if dtype == T_STRING:
            return self.strings[value]
        if raw != NO_INDEX:
            return self.strings[raw]
        if dtype == T_BOOL:
            return value != 0
        if dtype in (T_INT_DEC, T_INT_HEX):
            return value
        if dtype == T_REFERENCE:
            return ('ref', value)
        return (dtype, value)

def identity(data):
    """(包名, versionCode, versionName, 可调试)：直接读清单，不依赖 aapt2。"""
    m = Manifest(data)
    package = m.get('manifest', 'package', android=False)
    code = m.get('manifest', 'versionCode')
    if not isinstance(package, str) or not isinstance(code, int):
        raise AxmlError('清单缺包名或 versionCode')
    return package, code, m.get('manifest', 'versionName'), m.get('application', 'debuggable') is True


def read_manifest(path):
    if str(path).endswith('.xml'):
        with open(path, 'rb') as f:
            return f.read()
    with zipfile.ZipFile(path) as z:
        return z.read('AndroidManifest.xml')


def main(argv):
    if len(argv) != 2 or argv[0] != 'dump':
        print(__doc__, file=sys.stderr)
        return 2
    m = Manifest(read_manifest(argv[1]))
    for tag, name, android in (('manifest', 'package', False), ('manifest', 'versionCode', True),
                               ('manifest', 'versionName', True), ('application', 'label', True),
                               ('application', 'icon', True), ('application', 'debuggable', True)):
        print(f'{tag}.{name}={m.get(tag, name, android)!r}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
