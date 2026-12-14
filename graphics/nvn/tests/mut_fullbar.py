#!/usr/bin/env python3
# 给 t_nvn_producer_barrier 造变异副本（runtime/tests/mk/nvn_producer_barrier.mk 调）：把 nvn_mtl.m 的绘制遍收尾改回全屏障（12-03 之前的缺省 full）。用法：mut_fullbar.py <nvn_mtl.m> <副本>
import sys
s = open(sys.argv[1], encoding='utf-8').read()
a = 'static inline void enc_r_end_pass(id e) {\n'
assert s.count(a) == 1, '变异点没找到：enc_r_end_pass 的开头变了，同步改这里'
open(sys.argv[2], 'w', encoding='utf-8').write(s.replace(a, a + '    m4_end(e); return;   // 变异：恢复全屏障收尾\n'))
