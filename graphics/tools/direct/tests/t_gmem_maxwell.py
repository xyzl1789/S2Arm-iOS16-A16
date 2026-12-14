#!/usr/bin/env python3
# Maxwell（Switch 1）着色器里追不到存储缓冲的全局访存走内存池表，不再整条删掉（#2320，compat 补丁 raw-gmem-maxwell）。
#   硬件的 LDG / STG / ATOM 按 64 位地址裸访存、不需要存储缓冲；地址是从内存 / 用户常量缓冲读来的（不是驱动常量缓冲里的存储缓冲描述符）时，
#   GlobalToStorage 追不到槽。改前：Ampere 代码走池表，Maxwell 代码记一条「Failed to find storage buffer…」后把读改成 0、写整条删掉
#   （一款运动游戏的顶点着色器按地址表重置间接绘制记录头，写被删 → 记录的 count 只涨不清、实例数恒 0 → 涨出本记录写坏下一条的参数，画不完）。
# 夹具现造、不含游戏数据：一支计算着色器（控制段魔数 34127698 = NVN1，不是 Ampere 的版本 0xc9）
#   MOV R0, c[3][0]；MOV R1, c[3][4]（一个存储缓冲的基址，追得到）；LDG.E.64 R2, [R0]（从这个缓冲里读出一个 64 位地址）；MOV32I R4, 1；STG.E.32 [R2], R4；EXIT
#   STG 的地址是从内存读来的：GlobalToStorage 只追常量缓冲与局部 / 共享内存里存过的地址（FindBaseAddressCbFromMemory），追不到槽——与那款游戏同形。
#   编码按 Ryujinx 解码器的字段（InstMovC / InstMov32i / InstLdg / InstStg，Decoders/InstDecoders.cs；操作码 InstTable.cs），守卫谓词 PT（16..19 = 7）。
# 期望按翻译器的规则手推（不跑被测实现推）：
#   ① 翻译备注有「operation "Store" traced to no storage buffer」、没有「Failed to find storage buffer」
#   ② 反射里有池表绑定 gmem_map（可写：有写，Dsh.cs 按备注判 rw）与写记录 gmem_log
#   ③ MSL 里这次写没被删：有经物理地址写设备内存的语句（SPIRV-Cross 把 PhysicalStorageBuffer 指针译成 device 指针），值 1u
# 反证（手工，改动记录里写读数）：DSH_CMP_DLL 指向改动前的翻译器跑本单测，① ② ③ 全红。越出所有池的读得哨兵、写丢掉由宿主池表单测 t_nvn_gmem ③ 锁住，本单测不重复。
# 用法：python3 t_gmem_maxwell.py
import json, os, re, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE); import dshfn

PT = 7 << 16
def movc(rd, bank, byte_off): return 0x4C98000000000000 | 0xF << 39 | bank << 34 | (byte_off // 4) << 20 | PT | rd   # MOV Rd, c[bank][off]（InstMovC：偏移以字计 20..33，槽 34..38，车道掩码 39..42）
def mov32i(rd, imm): return 0x0100000000000000 | imm << 20 | 0xF << 12 | PT | rd   # MOV32I Rd, imm（InstMov32i：立即数 20..51，车道掩码 12..15）
def ldg_e64(rd, ra): return 0xEED0000000000000 | 5 << 48 | 1 << 45 | PT | ra << 8 | rd   # LDG.E.64 Rd, [Ra]（InstLdg：操作码 1110111011010xxx，大小 48..50 = 5 即 B64）
def stg_e32(ra, rv): return 0xEED8000000000000 | 4 << 48 | 1 << 45 | PT | ra << 8 | rv   # STG.E.32 [Ra], Rv（InstStg：E 64 位地址 45，大小 48..50 = 4 即 B32，地址寄存器 8..15，值寄存器 0..7）
SCHED, EXIT, BRA, NOP = 0x001F8000FFE007E0, 0xE30000000007000F, 0xE2400FFFFF87000F, 0x50B0000000070F00   # 同 t_dmsh_reuse.py 的调度字 / EXIT / 自跳 / NOP

ins = [movc(0, 3, 0), movc(1, 3, 4), ldg_e64(2, 0), mov32i(4, 1), stg_e32(2, 4), EXIT, BRA]
ins += [NOP] * (-len(ins) % 3)   # 三条一组
code = b''.join(struct.pack('<4Q', SCHED, *ins[i:i + 3]) for i in range(0, len(ins), 3))
ctl = bytearray(bytes.fromhex('34127698') + bytes(0x800)); struct.pack_into('<2I', ctl, 4 + 0x700, len(code), len(code))   # 同 t_dmsh_reuse.py：+0x700 c1 起止 = 代码区长度（没有 c1）

DSX = os.environ.get('DSX_LIB') or dshfn.DSX   # 同 t_dmsh_reuse.py：进程内 SPIRV-Cross 与加固在 libdsx 里
if not os.path.exists(DSX): print(f'✗ t_gmem_maxwell：缺 {DSX}（先 make -C graphics/dsx；DSX_LIB 可改）'); sys.exit(1)
fails = []
def check(cond, msg):
    print(('✓ ' if cond else '✗ ') + msg)
    if not cond: fails.append(msg)

r = dshfn.fn('ampere_compile', 'cs', code.hex(), bytes(ctl).hex(), json.dumps({'local': [1, 1, 1], 'shared': 0}), dsx=DSX)
if not isinstance(r, list) or len(r) != 2 or r[0] == 'fail':
    print(f'✗ t_gmem_maxwell：翻译失败 {r}'); sys.exit(1)
msl, refl = r[0], json.loads(r[1])
notes = refl.get('notes', [])
check(any('operation "Store" traced to no storage buffer' in n for n in notes) and not any('Failed to find storage buffer' in n for n in notes),
      f'① 备注：写走池表、没有「Failed to find」（实得 {notes}）')
kinds = {b.get('kind'): b for b in refl.get('bindings', [])}
check('gmem_map' in kinds and kinds['gmem_map'].get('rw') is True and 'gmem_log' in kinds,
      f'② 反射：gmem_map 可写 + gmem_log（实得 {sorted(k for k in kinds if k)}）')
check(re.search(r'device\b[^;\n]*\*', msl) is not None and re.search(r'=\s*1u\s*;', msl) is not None,
      '③ MSL：经 device 指针写、值 1u（写没被删成空函数）')

if fails: print(f'✗ t_gmem_maxwell：{len(fails)} 项不符'); sys.exit(1)
print('✓ t_gmem_maxwell：3 项全过（Maxwell 追不到存储缓冲的写走池表）')
