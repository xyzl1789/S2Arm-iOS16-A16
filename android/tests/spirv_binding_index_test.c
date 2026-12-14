// Test real parse + build for graphics and compute with the same six image declarations.
#define main graphics_image_layout_main
#include "graphics_image_layout_test.c"
#undef main
#undef calloc
#include <time.h>

#include "../native/direct/spirv_storage.h"
#include "../native/nvn/nvn_vk_image_index.inc"

// Frozen readers from 2b66f92ec. Keep independent of the production index.
#define sampled_decl legacy_sampled_decl
static int texture_buffer_kind(const void *bytes, size_t size, uint32_t set, uint32_t binding, int image) {
    const uint8_t *p = bytes;
    if (!p || size < 20 || (size & 3u) || s2a_spv_word(p) != 0x07230203u) return -1;
    uint32_t bound = s2a_spv_word(p + 12);
    if (!bound || bound > (1u << 20)) return -1;
    struct item { size_t pos; uint32_t set, binding; unsigned has_set:1, has_binding:1; };
    struct item *ids = calloc(bound, sizeof *ids);
    if (!ids) return -1;
    size_t words = size / 4;
    int result = -1, found = 0;
    for (size_t pos = 5; pos < words;) {
        uint32_t opword = s2a_spv_word(p + 4*pos), count = opword >> 16, op = opword & 65535u;
        if (!count || count > words - pos) goto done;
        uint32_t id = 0;
        if ((op == 25 && count >= 9) || (op == 27 && count >= 3) ||
            ((op == 28 || op == 29) && count >= 3) || (op == 32 && count >= 4))
            id = s2a_spv_word(p + 4*(pos + 1));
        else if (op == 59 && count >= 4) id = s2a_spv_word(p + 4*(pos + 2));
        else if (op == 71 && count >= 4) {
            id = s2a_spv_word(p + 4*(pos + 1));
            uint32_t dec = s2a_spv_word(p + 4*(pos + 2)), value = s2a_spv_word(p + 4*(pos + 3));
            if (!id || id >= bound) goto done;
            if (dec == 34) { if (ids[id].has_set) goto done; ids[id].has_set = 1; ids[id].set = value; }
            if (dec == 33) { if (ids[id].has_binding) goto done; ids[id].has_binding = 1; ids[id].binding = value; }
            id = 0;
        }
        if (id) { if (id >= bound || ids[id].pos) goto done; ids[id].pos = pos; }
        pos += count;
    }
    for (uint32_t v = 1; v < bound; v++) {
        if (!ids[v].has_set || !ids[v].has_binding || ids[v].set != set || ids[v].binding != binding) continue;
        if (++found != 1 || !ids[v].pos) goto done;
        size_t pos = ids[v].pos;
        if ((s2a_spv_word(p + 4*pos) & 65535u) != 59 || s2a_spv_word(p + 4*(pos + 3)) != 0) goto done;
        uint32_t id = s2a_spv_word(p + 4*(pos + 1));
        if (!id || id >= bound || !ids[id].pos) goto done;
        pos = ids[id].pos;
        if ((s2a_spv_word(p + 4*pos) & 65535u) != 32 || s2a_spv_word(p + 4*(pos + 2)) != 0) goto done;
        id = s2a_spv_word(p + 4*(pos + 3));
        for (uint32_t steps = 0; steps < bound; steps++) {
            if (!id || id >= bound || !ids[id].pos) goto done;
            pos = ids[id].pos;
            uint32_t op = s2a_spv_word(p + 4*pos) & 65535u;
            if (op == 27 || op == 28 || op == 29) { id = s2a_spv_word(p + 4*(pos + 2)); continue; }
            if (op != 25) goto done;
            uint32_t dim = s2a_spv_word(p + 4*(pos + 3));
            uint32_t arrayed = s2a_spv_word(p + 4*(pos + 5)), ms = s2a_spv_word(p + 4*(pos + 6));
            uint32_t sampled = s2a_spv_word(p + 4*(pos + 7));
            if (dim > 6 || arrayed > 1 || ms > 1 || sampled > 2 || sampled == (image ? 1u : 2u)) goto done;
            if (dim == 5 && (arrayed || ms)) goto done;
            result = dim == 5;
            break;
        }
    }
done:
    free(ids);
    return found == 1 ? result : -1;
}

static void sampled_decl(const void *blob, size_t bytes, uint32_t set, uint32_t binding, uint8_t *dtt, uint8_t *dcls, uint8_t *ifmt) {
    const uint32_t *w = blob;
    if (!w || bytes < 20 || bytes % 4 || w[0] != 0x07230203u || !w[3] || w[3] > 0x100000u) return;
    uint32_t bound = w[3]; size_t words = bytes / 4;
    struct decl_id { size_t off; uint32_t set, binding; };
    struct decl_id *ids = calloc(bound, sizeof *ids);
    if (!ids) return;
    for (uint32_t id = 0; id < bound; id++) ids[id].set = ids[id].binding = UINT32_MAX;
    for (size_t pos = 5; pos < words;) {
        uint32_t count = w[pos] >> 16, op = w[pos] & 0xffffu;
        if (!count || count > words - pos) goto done;
        const uint32_t *q = w + pos;
        uint32_t id = 0;
        switch (op) {
        case 21: if (count >= 4) id = q[1]; break;   // OpTypeInt
        case 22: if (count >= 3) id = q[1]; break;   // OpTypeFloat
        case 25: if (count >= 9) id = q[1]; break;   // OpTypeImage
        case 27: if (count >= 3) id = q[1]; break;   // OpTypeSampledImage
        case 28: if (count >= 4) id = q[1]; break;   // OpTypeArray
        case 29: if (count >= 3) id = q[1]; break;   // OpTypeRuntimeArray
        case 32: if (count >= 4) id = q[1]; break;   // OpTypePointer
        case 59: if (count >= 4) id = q[2]; break;   // OpVariable
        case 71:
            if (count >= 4 && q[1] < bound) {
                if (q[2] == 34) ids[q[1]].set = q[3];
                if (q[2] == 33) ids[q[1]].binding = q[3];
            }
            break;
        default: break;
        }
        if (id && id < bound) ids[id].off = pos;
        pos += count;
    }
    for (uint32_t var = 1; var < bound; var++) {
        if (ids[var].set != set || ids[var].binding != binding || !ids[var].off) continue;
        const uint32_t *q = w + ids[var].off;
        if ((q[0] & 0xffffu) != 59 || q[3] != 0) continue;
        uint32_t id = q[1];
        if (id >= bound || !ids[id].off) continue;
        q = w + ids[id].off;
        if ((q[0] & 0xffffu) != 32) continue;
        id = q[3];
        // 限制步数，损坏的类型环不会卡住装载。
        for (uint32_t step = 0; step < bound && id < bound && ids[id].off; step++) {
            q = w + ids[id].off;
            uint32_t op = q[0] & 0xffffu;
            if (op == 28 || op == 29) { id = q[2]; continue; }
            if (op == 27) {
                id = q[2];
                if (id >= bound || !ids[id].off) break;
                q = w + ids[id].off;
            } else if (op != 25) break;
            if ((q[0] & 0xffffu) != 25) break;
            uint32_t type = q[2], dim = q[3], depth = q[4], arrayed = q[5], ms = q[6];
            if (arrayed > 1 || ms > 1 || depth > 2 || type >= bound || !ids[type].off) break;
            int target = -1;
            if (dim == 0 && !ms) target = arrayed ? NVN_TEXTURE_TARGET_1D_ARRAY : NVN_TEXTURE_TARGET_1D;
            else if (dim == 1) target = ms ?
                (arrayed ? NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY : NVN_TEXTURE_TARGET_2D_MULTISAMPLE) :
                (arrayed ? NVN_TEXTURE_TARGET_2D_ARRAY : NVN_TEXTURE_TARGET_2D);
            else if (dim == 2 && !arrayed && !ms) target = NVN_TEXTURE_TARGET_3D;
            else if (dim == 3 && !ms) target = arrayed ? NVN_TEXTURE_TARGET_CUBEMAP_ARRAY : NVN_TEXTURE_TARGET_CUBEMAP;
            else if (dim == 5 && !arrayed && !ms) target = NVN_TEXTURE_TARGET_BUFFER;
            if (target < 0) break;
            const uint32_t *sample = w + ids[type].off;
            uint32_t op_type = sample[0] & 0xffffu;
            if (op_type != 22 && (op_type != 21 || sample[3] > 1)) break;
            *dtt = (uint8_t)(target + 1);
            *dcls = depth == 1 ? 3 : op_type == 21 ? (sample[3] ? 2 : 1) : 0;
            if (ifmt && q[8] < 256) *ifmt = (uint8_t)q[8];
            goto done;
        }
    }
done:
    free(ids);
}
#undef sampled_decl

static void compare_binding(struct fd_stage *stage, const char *name, uint32_t set, uint32_t binding) {
    const struct image_slot *slot = stage_image_slot(stage, set, binding);
    int actual[2] = {slot ? slot->sampled_buffer : -1, slot ? slot->storage_buffer : -1};
    for (int image = 0; image <= 1; image++) {
        int old = texture_buffer_kind(stage->spirv, stage->spirv_bytes, set, binding, image);
        if (old != actual[image]) {
            fprintf(stderr, "FAIL: %s (%u,%u) image=%d old=%d indexed=%d\n", name, set, binding, image, old, actual[image]);
            fails++;
        }
    }
    uint8_t old[3] = {241, 242, 243}, indexed[3] = {241, 242, 243};
    legacy_sampled_decl(stage->spirv, stage->spirv_bytes, set, binding, old, old+1, old+2);
    sampled_decl(stage, set, binding, indexed, indexed+1, indexed+2);
    if (memcmp(old, indexed, sizeof old)) {
        fprintf(stderr, "FAIL: %s (%u,%u) declaration %u/%u/%u vs %u/%u/%u\n", name, set, binding,
                old[0], old[1], old[2], indexed[0], indexed[1], indexed[2]);
        fails++;
    }
}

static void edge_cases(void) {
    const char *names[] = {"two variables", "repeated decorations", "cyclic arrays", "array of sampled images",
                           "zero word count", "overlong instruction"};
    const struct img_decl decl[] = {{2,1,0},{1,5,33}};
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        module_build(decl, 2);
        g_w[3] = 16;
        // Redirect the first variable's pointer to an array type.
        if (i == 2 || i == 3) {
            for (size_t j = 5; j < g_n; j += g_w[j] >> 16)
                if ((g_w[j] & 65535) == SpvOpTypePointer && g_w[j+1] == 5) g_w[j+3] = 10;
            op(SpvOpConstant, 4, 1u, 15u, 2u);
            op(SpvOpTypeArray, 4, 10u, 11u, 15u);
            if (i == 2) op(SpvOpTypeRuntimeArray, 3, 11u, 10u);
            else op(SpvOpTypeSampledImage, 3, 11u, 4u);
        }
        if (i == 0) g_w[20] = 0; // second variable's Binding literal
        if (i == 1) {
            op(SpvOpDecorate, 4, 6u, (unsigned)SpvDecorationBinding, 2u);
            op(SpvOpDecorate, 4, 6u, (unsigned)SpvDecorationDescriptorSet, 3u);
        }
        if (i == 4) g_w[g_n++] = 0;
        if (i == 5) g_w[g_n++] = (9u << 16) | SpvOpTypeImage;
        struct fd_stage stage = {.present=1, .spirv=(uint8_t *)g_w, .spirv_bytes=g_n*4};
        for (unsigned b = 0; b <= 2; b++) compare_binding(&stage, names[i], 3, b);
        free(stage.images);
    }
}

// For checked-in compiler output, discover every decorated coordinate independently.
static int compare_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 1;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return 1; }
    long size = ftell(f);
    rewind(f);
    if (size < 20 || size % 4) { fclose(f); return 1; }
    uint32_t *words = malloc((size_t)size);
    if (!words || fread(words, 1, (size_t)size, f) != (size_t)size) { free(words); fclose(f); return 1; }
    fclose(f);
    int rc = 1;
    struct fd_stage stage = {.present=1, .spirv=(uint8_t *)words, .spirv_bytes=(size_t)size};
    if (words[0] != SpvMagicNumber || !words[3] || words[3] > (1u << 20)) goto done;
    struct coordinate { uint32_t set, binding; unsigned mask; };
    struct coordinate *coords = calloc(words[3], sizeof *coords);
    if (!coords) goto done;
    size_t n = (size_t)size/4;
    for (size_t pos = 5; pos < n;) {
        const uint32_t *q = words + pos;
        unsigned count = q[0] >> 16;
        if (!count || count > n-pos) goto free_coords;
        if ((q[0] & 65535) == SpvOpDecorate && count >= 4 && q[1] < words[3]) {
            struct coordinate *v = &coords[q[1]];
            if (q[2] == SpvDecorationBinding) { v->binding = q[3]; v->mask |= 1; }
            if (q[2] == SpvDecorationDescriptorSet) { v->set = q[3]; v->mask |= 2; }
        }
        pos += count;
    }
    for (uint32_t i = 1; i < words[3]; i++)
        if (coords[i].mask == 3) compare_binding(&stage, path, coords[i].set, coords[i].binding);
    compare_binding(&stage, path, 65535, 65535); // absent binding, including modules without resources
    rc = 0;
free_coords:
    free(coords);
done:
    free(stage.images); free(words);
    return rc;
}

enum { MODULE_BOUND = 1009 };
static unsigned bound_allocations;
void *count_reflection_calloc(size_t n, size_t size) {
    if (n == MODULE_BOUND && size >= 12) ++bound_allocations;
    return calloc(n, size);
}

static void print_program(const struct rp_prog *p, unsigned st) {
    printf("program %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n",
           p->attr_mask, p->color_out_mask, p->support_bytes, p->spill_bytes, p->binst_unread,
           p->is_compute, p->z_raw, p->layer_out, p->adv_blend, p->lib_sourced, p->lib_bad,
           p->fu_readonly_stages, p->fu_storage_stages, p->c1_ok, p->nusrc, st, p->nent[st]);
    for (unsigned i = 0; i < p->nent[st]; ++i) {
        const nvn_gpu_layout_ent *e = &p->ent[st][i];
        printf("layout %u %u %u %u %u %u %u %u %u %u %u decl %u %u %u unused %u\n",
               e->set, e->binding, e->cls, e->src_kind, e->src_reg, e->src_reg2, e->src_off,
               e->access, e->stages, e->count, e->aid, p->dtt[st][i], p->dcls[st][i],
               p->difmt[st][i], p->sampler_unused[st][i]);
    }
    for (unsigned i = 0; i < p->nusrc; i++) {
        const struct rp_usrc *u = &p->usrc[i];
        printf("usrc %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n",
               u->tex.reg, u->tex.off, u->tex.sid, u->tex.pair, u->tex.pair_sid, u->tex.pair_reg, u->tex.pair_off,
               u->samp_kind, u->samp_reg, u->samp_pool, u->samp.reg, u->samp.off, u->samp.sid, u->samp.pair,
               u->samp.pair_sid, u->samp.pair_reg, u->samp.pair_off);
    }
}

static int check_build(int compute, unsigned iterations) {
    const struct img_decl decl[] = {{1,1,33}, {2,1,0}, {3,5,25}, {1,1,33}, {2,1,0}, {3,1,25}};
    module_build(decl, 6);
    g_w[3] = MODULE_BOUND;
    char spv[2048], bindings[1536] = "";
    b64((const uint8_t *)g_w, g_n * 4, spv);
    const char *stage = compute ? "cs" : "fs";
    for (int i = 0; i < 6; ++i) {
        size_t off = strlen(bindings);
        snprintf(bindings + off, sizeof bindings - off,
                 "%s{\"kind\":\"image\",\"set\":3,\"binding\":%d,\"count\":1,\"stage\":\"%s\",\"slot\":%d}",
                 i ? "," : "", i, stage, 72 + 2*i);
    }
    size_t off = strlen(bindings);
    snprintf(bindings + off, sizeof bindings - off,
             ",{\"kind\":\"texture\",\"set\":1,\"binding\":11,\"count\":1,\"stage\":\"%s\","
             "\"uboSlot\":2,\"uboOffset\":16,\"constSampler\":7}", stage);
    char json[8192];
    int n = snprintf(json, sizeof json,
        "{\"schema\":\"s2a-direct-program-v2\",\"content\":{\"contract\":\"s2a-direct-program-content-v2\","
        "\"kind\":\"%s\",\"hasUnalignedStorageBuffer\":false,\"c0Reads\":null,\"supportReads\":null,"
        "\"supportLayout\":{\"requiredSize\":2608},\"stages\":[%s{\"stage\":\"%s\",\"spirv\":\"%s\"}],"
        "\"bindings\":[%s]}}", compute ? "compute" : "graphics",
        compute ? "" : "{\"stage\":\"vs\",\"spirv\":\"" S2A_TEST_VERT_1 "\"},", stage, spv, bindings);
    if (n <= 0 || (size_t)n >= sizeof json) return 1;
    struct s2a_source_entry_view views[RP_PROG_STAGES] = {0};
    uint8_t key[32] = {1};
    bound_allocations = 0;
    clock_t start = clock();
    for (unsigned i = 0; i < iterations; ++i) {
        struct entry *e = compute ? build_compute((const uint8_t *)json, n, views, key, key, 0)
                                  : build((const uint8_t *)json, n, views, 3, key, 0);
        if (!e || e->failed) { fprintf(stderr, "FAIL: %s build: %s\n", stage, g_last_red); return 1; }
        if (i == 0) print_program(&e->prog, compute ? 0 : 1);
        free(e);
    }
    fprintf(stderr, "%s: %u bound-sized reflection allocations for %u builds, %.0f ns/build\n",
            stage, bound_allocations, iterations, (clock() - start) * (1e9 / CLOCKS_PER_SEC) / iterations);
    if (bound_allocations > iterations) {
        fprintf(stderr, "FAIL: %s allocates a new ID table per binding\n", stage);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    unsigned iterations = argc == 2 && !strcmp(argv[1], "--bench") ? 2000u : 1u;
    edge_cases();
    if (iterations == 1) {
        for (int i = 1; i < argc; i++) if (compare_file(argv[i])) return 1;
        fprintf(stderr, "%d real SPIR-V modules compared\n", argc - 1);
    }
    int graphics = check_build(0, iterations);
    return check_build(1, iterations) || graphics || fails;
}
