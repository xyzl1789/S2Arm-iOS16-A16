// 核心与平台之间的契约（实现在 android/native/nro_rewrite.c，装载器 runtime/src/loader.c 调）：安卓运行时现场改写 NRO（ldr:ro LoadNro 时包里没有改写映像，游戏刚在内存里解开了整份 NRO：一款把 NRO 藏在自有加密归档里，出包时认不出）。
//   单一路径：ro 服务第一次 NroMap 回 1 → NroKeep 把游戏解开的字节交给 s2a_nro_rt_build（NRO→NSO、调改写器、产物进缓存）回 3
//   → ro 服务再调 NroMap，装载器在包里的表没找到时查这里的缓存（s2a_nro_rt_find），命中就登记进 NRO 表、照包里的 NRO 一样映射。
//   以后起局同一份 NRO 第一次 NroMap 就命中缓存，不再改写。
// 缓存：<App files 目录>/nro_rewrite/<改写约定 ABI>-<改写器源码指纹>/<NRO 的 SHA-256>/
//   nro.patched.bin / nro.fixups.tsv / nro.gates.tsv（改写器产物，另有 sites / gaps 表与 rewrite.log 留作诊断）+ entry.tsv（来源 SHA-256、NRO 大小、bss、
//   ABI、改写器指纹、三份产物各自的 SHA-256）。改写器改了（指纹变）就换一个目录，旧产物不再用。
// 准入口径：缓存不在导入清单里（不是电脑出的包），是本 App 从 ro 服务已核过「SHA-256 = 游戏 NRR 登记哈希」的字节自己做出来的；
//   s2a_nro_rt_build 再按字节核一遍 SHA-256 = 缓存键才做。读缓存时核 entry.tsv 的来源 SHA-256 / 大小 / bss / ABI / 改写器指纹与这次要装的一致、
//   三份产物的 SHA-256 与 entry.tsv 记的一致，有一处不对就整目录删掉、当没有（ro 服务随后重做）。
#pragma once
#include <stdint.h>
#include "../src/loader.h"

// 缓存里有这份 NRO、且核对全过：0；没有：ENOENT；有但坏了（已删）：EBADMSG；缓存根取不到：ENOTDIR
int s2a_nro_rt_find(const uint8_t sha[32], uint64_t size, uint64_t bss);
// 读一份产物（suffix = patched.bin / fixups.tsv / gates.tsv），核过 SHA-256 才给；out->lease 由调用方 free（= bytes）
int s2a_nro_rt_read(const uint8_t sha[32], const char *suffix, struct s2a_loader_blob *out);
// 游戏解开的整份 NRO → 改写进缓存：0 = 缓存就绪（这次做好，或已有完好的）；其余 = 失败（已打红行）
int s2a_nro_rt_build(const uint8_t sha[32], const uint8_t *nro, uint64_t size);
