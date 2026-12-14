// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// pipeprobe_host.c — host-side companion of the pipeprobe device binary (android/tools/pipeprobe.py builds it with
// the host C compiler). Same headers as the device side, no Vulkan:
//   pipeprobe_host classify <mask>     product subgroup-stage lowering (nvn_vk_subgroup_stage.h) with that
//                                      supportedStages mask; per file: <path> <model> <status 1/0/-1> <count>
//   pipeprobe_host reflect <outdir>    per file: <path> <model> ok push=<bytes> loc=<n> desc=<set.binding:type:count,...>
//                                      or <path> <model> skip <reason>, running the device side's layout
//                                      reflection (pipeprobe_spv.h); for fragment modules also writes the generated
//                                      pairing vertex shader to <outdir>/<basename>.vs.spv (for spirv-val)
// SPIR-V paths come on stdin, one per line.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvn_vk_subgroup_stage.h"
#include "pipeprobe_spv.h"

static uint32_t *read_words(const char *path, uint32_t *nw) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint32_t *w = n > 0 ? malloc((size_t)n) : NULL;
    if (w && fread(w, 1, (size_t)n, f) != (size_t)n) { free(w); w = NULL; }
    fclose(f);
    *nw = (uint32_t)(n / 4);
    return w;
}

static int reflect_one(const char *path, const char *outdir) {
    uint32_t nw = 0, *w = read_words(path, &nw);
    if (!w) { fprintf(stderr, "read %s failed\n", path); return 1; }
    struct pp_mod m;
    char why[256] = "";
    const char *err = pp_parse(&m, w, nw);
    struct pp_desc d[256];
    uint32_t nd = 0, nloc = 0, push = 0;
    struct pp_loc loc[PP_MAX_LOC];
    if (!err) err = pp_descriptors(&m, d, 256, &nd, why, sizeof why);
    if (!err && (push = pp_push_bytes(&m)) == PP_NONE) err = "push-constant size not computable";
    if (!err && m.model == 0) err = pp_locations(&m, 1, loc, &nloc, why, sizeof why);
    if (!err && m.model == 4) err = pp_locations(&m, 3, loc, &nloc, why, sizeof why);
    if (!err && m.model == 4) {
        uint32_t *vs = NULL, vn = 0;
        err = pp_emit_vs(&m, &vs, &vn, why, sizeof why);
        if (!err) {
            const char *base = strrchr(path, '/');
            base = base ? base + 1 : path;
            char out[4096];
            snprintf(out, sizeof out, "%s/%.*s.vs.spv", outdir, (int)(strcspn(base, ".")), base);
            FILE *f = fopen(out, "wb");
            if (!f || fwrite(vs, 4, vn, f) != vn) { fprintf(stderr, "write %s failed\n", out); free(vs); return 1; }
            fclose(f);
        }
        free(vs);
    }
    if (err) printf("%s %d skip %s\n", path, (int)m.model, err);
    else {
        printf("%s %d ok push=%u loc=%u desc=", path, (int)m.model, push, nloc);
        for (uint32_t i = 0; i < nd; i++) printf("%s%u.%u:%s:%u", i ? "," : "", d[i].set, d[i].binding, pp_desc_name(d[i].type), d[i].count);
        printf("\n");
    }
    pp_free(&m);
    free(w);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3 || (strcmp(argv[1], "classify") && strcmp(argv[1], "reflect"))) {
        fprintf(stderr, "usage: pipeprobe_host classify <mask> | reflect <outdir>   (SPIR-V paths on stdin)\n");
        return 2;
    }
    int classify = !strcmp(argv[1], "classify");
    uint32_t mask = classify ? (uint32_t)strtoul(argv[2], NULL, 0) : 0;
    char path[4096];
    while (fgets(path, sizeof path, stdin)) {
        path[strcspn(path, "\r\n")] = 0;
        if (!path[0]) continue;
        if (!classify) { if (reflect_one(path, argv[2])) return 1; continue; }
        uint32_t nw = 0, *w = read_words(path, &nw);
        if (!w) { fprintf(stderr, "read %s failed\n", path); return 1; }
        struct pp_mod m;
        int model = pp_parse(&m, w, nw) ? -1 : (int)m.model;
        pp_free(&m);
        uint32_t onw = 0, count = 0;
        int status = 0;
        uint32_t *o = nvn_vk_subgroup_stage(w, nw, mask, &onw, &count, &status);
        printf("%s %d %d %u\n", path, model, status, status == NVK_SG_REWRITTEN ? count : 0);
        free(o);
        free(w);
    }
    return 0;
}
