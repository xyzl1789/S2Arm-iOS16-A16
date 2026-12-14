// Save and load run in separate processes. Neither the LibPack JSON memo nor a
// previous shader handle can satisfy the first draw of the second process.
static int warm_case(const char *name) { return !strcmp(warm_fout_case, name); }

static void record_warm_pipe(const struct rp_shader_req *q, const struct rp_prog *p) {
    nvn_gpu_pipe_desc desc = {.prim=q->prim, .samples=1, .chmask={.mask=rp_S.chmask.mask & p->color_out_mask}};
    memcpy(desc.cfmt, q->rt_format, sizeof desc.cfmt);
    for (unsigned i = 0; i < 3; i++) desc.st[i].sh = p->sh[i];
    CHECK(nvk_pipe_warm_note_prog(&desc, p, NULL), "record the used pipeline");
}

static void test_warm_fout(const char *mode) {
    rp_shader_reset();
    CHECK(nvk_shader_open() == 0, "open shader session with default output adaptation");
    int gs = warm_case("points") || warm_case("triangles");
    if (!gs) rp_S.bser[2] = 0;
    bind_pools(7);
    struct rp_shader_req q = {.prim=warm_case("points") ? 0u : 4u, .rt_count=4,
        .rt_format={NVN_FORMAT_R11G11B10F, NVN_FORMAT_RGBA8UI, NVN_FORMAT_RGBA8UI, NVN_FORMAT_RG16UI}};
    if (warm_case("signed")) {
        q.rt_format[1] = q.rt_format[2] = NVN_FORMAT_RGBA8I;
        q.rt_format[3] = NVN_FORMAT_RG16I;
    }
    uint32_t mask = warm_case("zero") || warm_case("representative") ? 0 : warm_case("partial") ? 0x3f : 0xffff;
    rp_S.chmask.mask = mask;
    unsigned u = !mask || warm_case("signed") ? 0 : warm_case("partial") ? 2 : 14;
    unsigned s = warm_case("signed") ? 14 : 0;
    const struct rp_prog *p = NULL;
    if (!strcmp(mode, "save")) {
        CHECK(nvk_prog_warm_load() == 0 && nvk_pipe_warm_load() == 0, "begin with empty manifests");
        CHECK(!rp_shader_resolve(&q, &p) && p && p->lib_sourced &&
              fixture_fragment_outputs.uint_locations == u && fixture_fragment_outputs.sint_locations == s,
              "first session actually built the expected fragment");
        if (!p) return;
        if (warm_case("topology-conflict")) q.prim = 0;
        if (!warm_case("missing")) record_warm_pipe(&q, p);
        if (warm_case("conflict")) {
            // Historical representatives could have represented another recipe.
            q.rt_format[1] = NVN_FORMAT_RGBA8I;
            record_warm_pipe(&q, p);
        }
        if (warm_case("representative")) {
            // Zero mask: same float stage bytes and same handles, but different
            // canonical output types. The manifests must retain both identities.
            uint8_t first[32]; memcpy(first, p->identity, sizeof first);
            q.rt_format[1] = NVN_FORMAT_RGBA8I;
            CHECK(!rp_shader_resolve(&q, &p) && p && memcmp(first, p->identity, 32), "opposite integer input has its own identity");
            if (!p) return;
            record_warm_pipe(&q, p);
            const struct rp_prog *previous = p;
            q.rt_count = 5;
            q.rt_format[4] = NVN_FORMAT_RGBA8;
            rp_S.chmask.mask = 1;  // Only the Float output is written; all stage bytes stay identical.
            CHECK(!rp_shader_resolve(&q, &p) && p && p->lib_sourced &&
                  memcmp(previous->identity, p->identity, 32) &&
                  !memcmp(previous->sh, p->sh, sizeof p->sh) &&
                  !memcmp(previous->warm_identity, p->warm_identity, 32),
                  "same handles and numeric classes share a representative across write masks");
        }
        nvk_prog_warm_save();
        nvk_pipe_warm_save();
        return;
    }
    int count = warm_case("representative") ? 2 : 1;
    // representative 的第三份程序与第二份共用代表：按「变体」（rec.alias）单独记一条，读回排在尾档，take 不给它
    int variants = warm_case("representative") ? 1 : 0;
    CHECK(nvk_prog_warm_load() == count + variants, "restore each program identity");
    CHECK(nvk_prog_warm_alias_pending() == variants, "same-content variant waits behind the representatives");
    CHECK(nvk_pipe_warm_load() == (warm_case("missing") ? 0 : warm_case("conflict") ? 2 : count), "restore pipeline recipes");
    const struct rp_prog *published[2] = {0};
    for (int i = 0; i < count; i++) {
        struct nvk_prog_rec rec;
        if (!nvk_prog_warm_take(&rec)) { CHECK(0, "missing saved program"); return; }
        uint32_t writes = UINT32_MAX;
        int proved = nvk_pipe_warm_color_writes(rec.identity, rec.stage_mask, &rec.draw, &writes);
        if (warm_case("topology-conflict")) CHECK(!proved, "foreign topology cannot prove a write mask");
        if (warm_case("missing")) CHECK(!proved, "absent recipe cannot prove a zero write mask");
        if (warm_case("conflict")) CHECK(!proved, "contradictory numeric classes invalidate all matching recipes");
        if (warm_case("partial")) CHECK(proved && writes == mask, "recipe preserves the exact written components");
        if (warm_case("zero")) CHECK(proved && writes == 0, "recorded zero write mask is proved");
        if (warm_case("c1")) {
            struct nvk_prog_rec incomplete = rec;
            incomplete.c1_ok = 0;
            const struct rp_prog *bad = NULL;
            CHECK(nvk_prog_warm_build(&incomplete) < 0 && !rp_shader_prog_by_identity(rec.identity, &bad),
                  "missing required C1 refuses publication");
        }
        if (warm_case("incompatible")) {
            CHECK(nvk_prog_warm_build(&rec) < 0 && !rp_shader_prog_by_identity(rec.identity, &p),
                  "known Uint recipe refuses a float module that cannot be adapted");
            uint64_t mismatch = nvn_unimpl_count("shader", "lib_output_numeric_mismatch");
            CHECK(mismatch == 0, "warm rejection does not report a foreground output mismatch");
            fake_gs_result_mode = 1;
            CHECK(!rp_shader_resolve(&q, &p) && p && !p->lib_sourced,
                  "first draw also rejects incompatible LibPack output");
            CHECK(nvn_unimpl_count("shader", "lib_output_numeric_mismatch") == mismatch + 1,
                  "first draw retries the library after warm rejection");
            return;
        }
        CHECK(!nvk_prog_warm_build(&rec), "publish saved program at startup");
        CHECK(rp_shader_prog_by_identity(rec.identity, &published[i]) && published[i], "program is resident before first draw");
        if (gs) CHECK(gs_blob_bytes[2] == (warm_case("points") ? 24u : 28u), "warm geometry matches saved topology");
    }
    if (count == 2) CHECK(published[0] && published[1] &&
                          memcmp(published[0]->warm_identity, published[1]->warm_identity, 32),
                          "same handles with different numeric classes retain separate representatives");
    for (int i = 0; i < count; i++) {
        if (i) q.rt_format[1] = NVN_FORMAT_RGBA8I;
        int loads = shader_load_count;
        int retry = warm_case("conflict") || warm_case("missing") || warm_case("topology-conflict");
        CHECK(fixture_fragment_outputs.uint_locations == (retry ? 0 : u) &&
              fixture_fragment_outputs.sint_locations == s, "startup module has the expected output classes");
        CHECK(!rp_shader_resolve(&q, &p) && p && p->lib_sourced &&
              fixture_fragment_outputs.uint_locations == u && fixture_fragment_outputs.sint_locations == s,
              "first draw accepts only a matching module");
        CHECK(retry ? shader_load_count > loads : shader_load_count == loads,
              "first draw rebuild is confined to missing or contradictory recipes");
        if (!retry) CHECK(p == published[0] || (count == 2 && p == published[1]), "first draw retains its warmed object");
        if (warm_case("c1")) CHECK(p && (p->c1_ok & 2u) && p->c1_len[1] >= 256 && p->c1[1][0] == 0x55,
                                   "published program retains original C1 bytes");
    }
}
