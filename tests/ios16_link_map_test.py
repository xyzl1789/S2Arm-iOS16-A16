# SPDX-License-Identifier: Apache-2.0
"""有效链接图要区分原生导入入口和同名弱桩。"""
import unittest
from ios16_link_map import verify


MAP = '''# Object files:
[ 1] /build/libs2a_cs.a[7](all.o)
[ 2] /build/obj_app/runtime_src_host_main.c.o
[ 3] /build/obj_app/ios_app.m.o
[ 4] /build/library.o
[ 5] /build/bridge.o
# Symbols:
0x100 0x10 [ 1] _S2A_Init
0x110 0x10 [ 2] _main
0x120 0x10 [ 3] _s2a_shell_pick_s2arm
0x130 0x10 [ 3] _s2a_shell_pick_game_data
0x140 0x10 [ 3] _s2a_shell_install_game
0x150 0x10 [ 4] _s2a_shell_library_vc
0x160 0x10 [ 5] _s2a_shell_set_play_handler
0x170 0x10 [ 5] _s2a_shell_play
# Dead Stripped Symbols:
0x180 0x10 [ 5] _s2a_shell_pick_s2arm
'''


class LinkMapTest(unittest.TestCase):
    def test_valid(self):
        verify(MAP.splitlines(), full=True)
        verify(MAP.split('0x110')[0].splitlines())

    def test_wrong_provider(self):
        for old, new in [('[ 3] _s2a_shell_pick_s2arm', '[ 5] _s2a_shell_pick_s2arm'),
                         ('[ 1] _S2A_Init', '[ 2] _S2A_Init'),
                         ('_s2a_shell_play', '_s2a_shell_no_play'),
                         ('# Dead', '0x180 0x10 [ 2] _s2a_compat_main\n# Dead')]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                verify(MAP.replace(old, new).splitlines(), full=True)


if __name__ == '__main__':
    unittest.main()
