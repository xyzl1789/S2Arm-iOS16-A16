// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// The graphics emitter has already matched the pack's drvcb bank 0 to one
// set-0 Uniform Block. Prove the byte reads of that exact binding in the
// final module. A missing proof keeps the ordinary indirect firstInstance copy.
#ifndef S2A_LIBPACK_C0_READS_H
#define S2A_LIBPACK_C0_READS_H

enum { LP_C0_WORDS = 0xa00 / 4, LP_C0_MAX_IDS = 16384, LP_C0_MAX_BYTES = 128 * 1024 };
struct lp_c0_id {
    const uint32_t *decl;
    uint32_t value_type, first_word, word_count;
};

static const uint32_t *lp_c0_decl(const struct lp_c0_id *ids, uint32_t bound,
                                  uint32_t id, unsigned op, unsigned wc) {
    const uint32_t *p = id < bound ? ids[id].decl : NULL;
    return p && p[0] == ((wc << 16) | op) ? p : NULL;
}

static int lp_c0_const(const struct lp_c0_id *ids, uint32_t bound, uint32_t id, uint32_t *value) {
    const uint32_t *c = lp_c0_decl(ids, bound, id, SpvOpConstant, 4);
    const uint32_t *t = c ? lp_c0_decl(ids, bound, c[1], SpvOpTypeInt, 4) : NULL;
    if (!t || t[2] != 32) return 0;
    *value = c[3];
    return 1;
}

// For debug/declaration words distinguish IDs from literals just as the
// output adapter does. Accept only the logical Shader grammar we understand.
static int lp_c0_operand(const uint32_t *p, unsigned op, unsigned wc, unsigned j) {
    if (op == SpvOpMemberDecorate) {
        if (wc == 4 && p[3] == SpvDecorationInvariant) return j == 1;
        return wc == 5 && (p[3] == SpvDecorationOffset || p[3] == SpvDecorationBuiltIn) ? j == 1 : -1;
    }
    if (op == SpvOpDecorate) {
        if (wc < 3) return -1;
        if (p[2] == SpvDecorationInvariant || p[2] == SpvDecorationRelaxedPrecision) return wc == 3 ? j == 1 : -1;
        if (p[2] == SpvDecorationSpecId) return wc == 4 ? j == 1 : -1;
    }
    if (op == SpvOpExtInst && wc < 5) return -1;
    return fout_id_operand(p, op, wc, j);
}

static int lp_c0_read_words(const uint32_t *w, size_t nw, uint32_t binding,
                            struct lp_c0_id *ids, uint8_t reads[LP_C0_WORDS]) {
    const uint32_t bound = w[3];
    uint32_t root = 0, ext = 0;
    int logical = 0, entry = 0;
    // Index the declarations once. Binding uniqueness, Block and DescriptorSet
    // were checked by lp_spv_binding_is_set0_ubo at the drvcb emission site.
    for (size_t i = 5; i < nw; ) {
        const uint32_t *p = w + i;
        unsigned wc = p[0] >> 16, op = p[0] & 65535;
        if (!wc || wc > nw - i || lp_c0_operand(p, op, wc, 0) < 0) return 0;
        unsigned id_word = 0;
        switch (op) {
        case SpvOpTypeFloat: case SpvOpTypeInt: case SpvOpTypeVector: case SpvOpTypeStruct:
        case SpvOpTypeArray: case SpvOpTypePointer: id_word = 1; break;
        case SpvOpConstant: case SpvOpVariable: id_word = 2; break;
        case SpvOpMemoryModel:
            if (wc != 3 || p[1] != SpvAddressingModelLogical || p[2] != SpvMemoryModelGLSL450 || logical++) return 0;
            break;
        case SpvOpExtInstImport:
            if (wc != 6 || memcmp(p + 2, "GLSL.std.450", 13) || ext || !p[1] || p[1] >= bound) return 0;
            ext = p[1]; break;
        case SpvOpExtInst:
            if (!ext || p[3] != ext) return 0;
            break;
        case SpvOpEntryPoint:
            if (wc < 5 || memcmp(p + 3, "main", 5) || entry++) return 0;
            break;
        case SpvOpDecorate:
            if (wc == 4 && p[2] == SpvDecorationBinding && p[3] == binding) {
                if (root) return 0;
                root = p[1];
            }
            break;
        }
        if (id_word) {
            if (wc <= id_word || !p[id_word] || p[id_word] >= bound || ids[p[id_word]].decl) return 0;
            ids[p[id_word]].decl = p;
        }
        i += wc;
    }
    if (!logical || !entry || !root) return 0;
    const uint32_t *var = lp_c0_decl(ids, bound, root, SpvOpVariable, 4);
    const uint32_t *ptr = var ? lp_c0_decl(ids, bound, var[1], SpvOpTypePointer, 4) : NULL;
    const uint32_t *block = ptr ? lp_c0_decl(ids, bound, ptr[3], SpvOpTypeStruct, 3) : NULL;
    const uint32_t *array = block ? lp_c0_decl(ids, bound, block[2], SpvOpTypeArray, 4) : NULL;
    const uint32_t *vec = array ? lp_c0_decl(ids, bound, array[2], SpvOpTypeVector, 4) : NULL;
    if (!vec || vec[3] != 4 || var[3] != SpvStorageClassUniform || ptr[2] != SpvStorageClassUniform) return 0;
    const uint32_t *scalar = lp_c0_decl(ids, bound, vec[2], SpvOpTypeFloat, 3);
    if (!scalar) scalar = lp_c0_decl(ids, bound, vec[2], SpvOpTypeInt, 4);
    uint32_t count;
    if (!scalar || scalar[2] != 32 || !lp_c0_const(ids, bound, array[3], &count) || !count) return 0;

    unsigned offsets = 0, strides = 0;
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        const uint32_t *p = w + i;
        unsigned wc = p[0] >> 16, op = p[0] & 65535;
        if (op == SpvOpMemberDecorate && p[1] == block[1]) {
            if (p[2] || p[3] != SpvDecorationOffset || p[4] || offsets++) return 0;
        }
        if (op == SpvOpDecorate && p[1] == array[1] && p[2] == SpvDecorationArrayStride) {
            if (p[3] != 16 || strides++) return 0;
        }
        if ((op != SpvOpAccessChain && op != SpvOpInBoundsAccessChain) || wc < 4 || p[3] != root) continue;
        if ((wc != 6 && wc != 7) || !p[2] || p[2] >= bound || ids[p[2]].word_count || ids[p[2]].decl) return 0;
        uint32_t member, index, component = 0;
        if (!lp_c0_const(ids, bound, p[4], &member) || member ||
            !lp_c0_const(ids, bound, p[5], &index) || index >= count || index >= LP_C0_WORDS / 4 ||
            (wc == 7 && (!lp_c0_const(ids, bound, p[6], &component) || component >= 4))) return 0;
        const uint32_t *result = lp_c0_decl(ids, bound, p[1], SpvOpTypePointer, 4);
        if (!result || result[2] != SpvStorageClassUniform || result[3] != (wc == 7 ? scalar[1] : vec[1])) return 0;
        ids[p[2]].value_type = result[3];
        ids[p[2]].first_word = index * 4 + component;
        ids[p[2]].word_count = wc == 7 ? 1 : 4;
    }
    if (!offsets || !strides) return 0;
    // Check uses after collecting every derived pointer, including forward
    // references through Phi. Only a direct load of the proven type can read it.
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        const uint32_t *p = w + i;
        unsigned wc = p[0] >> 16, op = p[0] & 65535;
        for (unsigned j = 1; j < wc; j++) {
            if (!lp_c0_operand(p, op, wc, j)) continue;
            uint32_t id = p[j];
            if (!id || id >= bound) return 0;
            if (id != root && !ids[id].word_count) continue;
            if (op == SpvOpName && j == 1) continue;
            if (id == root && ((op == SpvOpVariable && j == 2) ||
                (op == SpvOpDecorate && j == 1 && (p[2] == SpvDecorationBinding || p[2] == SpvDecorationDescriptorSet)) ||
                (op == SpvOpEntryPoint && j >= 5))) continue;
            if ((op == SpvOpAccessChain || op == SpvOpInBoundsAccessChain) && wc >= 6 && p[3] == root && (j == 2 || j == 3)) continue;
            if (op != SpvOpLoad || wc != 4 || j != 3 || id == root || p[1] != ids[id].value_type) return 0;
            memset(reads + ids[id].first_word, 1, ids[id].word_count);
        }
    }
    return 1;
}

static void lp_emit_static_c0_reads(struct jw *j, const uint8_t *spv, size_t n, uint32_t binding) {
    const uint32_t *w = (const uint32_t *)spv;
    if (n < 20 || (n & 3) || n > LP_C0_MAX_BYTES || !w[3] || w[3] > LP_C0_MAX_IDS) return;
    struct lp_c0_id *ids = calloc(w[3], sizeof *ids);
    if (!ids) return;
    uint8_t reads[LP_C0_WORDS] = {0};
    int known = lp_c0_read_words(w, n / 4, binding, ids, reads);
    free(ids);
    if (!known || reads[FD_C0_BASE_INSTANCE / 4]) return;
    const char *fields[] = {"c0Reads", "c0ReadsStatic"};
    for (unsigned f = 0; f < 2; f++) {
        jw_fmt(j, ",\"%s\":[", fields[f]);
        int comma = 0;
        for (unsigned i = 0; i < LP_C0_WORDS; ) {
            if (!reads[i]) { i++; continue; }
            unsigned first = i++;
            while (i < LP_C0_WORDS && reads[i]) i++;
            jw_fmt(j, "%s[%u,%u]", comma ? "," : "", first * 4, (i - first) * 4);
            comma = 1;
        }
        jw_str(j, "]");
    }
}
#endif
