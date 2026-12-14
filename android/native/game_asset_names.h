// 游戏局验签读面认哪些文件名（bridge.cpp read_game_asset）。C / C++ 都能编：宿主单测 android/tests/cheat_seed_test.py
// 把这份原样编进假读面，验 runtime/src/cpatch.c s2a_cheats_seed_source 走的是同一套名字规则。
#pragma once
#include <string.h>

// 整包一份、放在 modules/ 的可选表（main 旁边）：宽屏策略表 + 社区补丁表（#48 D2）。与 GameSession.java 准入名单一致
static const char *const k_optional_tables[] = {"widen_enable.handheld.tsv", "widen_enable.docked.tsv", "widen_full.handheld.tsv",
                                                "widen_full.docked.tsv", "widen_verified.tsv", "cpatch.tsv"};
static inline int optional_table(const char *name) {
    for (size_t i = 0; i < sizeof k_optional_tables / sizeof k_optional_tables[0]; i++)
        if (!strcmp(name, k_optional_tables[i])) return 1;
    return 0;
}

// NRO 子模块的读面名字（runtime/src/loader.c 安卓 s2a_nro_map / nro 表）：nro/nro_modules.tsv、nro/nro<N>.patched.bin|fixups.tsv|gates.tsv
static inline int nro_asset_name(const char *name) {
    if (strncmp(name, "nro/", 4)) return 0;
    name += 4;
    if (!strcmp(name, "nro_modules.tsv")) return 1;
    if (strncmp(name, "nro", 3)) return 0;
    const char *p = name + 3, *digits = p;
    while (*p >= '0' && *p <= '9') p++;
    if (p == digits || p - digits > 5) return 0;
    return !strcmp(p, ".patched.bin") || !strcmp(p, ".fixups.tsv") || !strcmp(p, ".gates.tsv");
}

// 随包金手指原文（runtime/src/cpatch.c s2a_cheats_seed_source，android/tools/make_pack.py ship_cheats）：名单 cheat-src.list、
//   原文 cheat-src.<原文件名>。原文件名只许字母数字和 . _ -，不以 . 开头，至多 200 字节（同 make_pack 进包的规则）
static inline int cheat_src_asset_name(const char *name) {
    if (strncmp(name, "cheat-src.", 10)) return 0;
    const char *p = name + 10;
    size_t n = strlen(p);
    if (!n || n > 200 || *p == '.') return 0;
    for (; *p; p++) {
        char c = *p;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return 0;
    }
    return 1;
}

// 不在起局登记表（asset_paths）里的名字：按名字规则到起局模块目录下读（NRO 子模块、随包金手指原文）
static inline int game_asset_by_rule(const char *name) { return nro_asset_name(name) || cheat_src_asset_name(name); }

// 缺了不算错的：可选表、NRO 表（没有 = 本款没有 NRO）、金手指名单（没有 = 本款没带金手指原文）
static inline int game_asset_optional(const char *name) {
    return optional_table(name) || !strcmp(name, "nro/nro_modules.tsv") || !strcmp(name, "cheat-src.list");
}
