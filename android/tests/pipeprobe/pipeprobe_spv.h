// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// pipeprobe_spv.h — SPIR-V side of pipeprobe (no Vulkan dependency, so the host helper pipeprobe_host.c can run the
// exact same reflection and vertex-shader emitter as the device binary).
//
//   pp_parse        index one module: defining instruction per id, decorations, global variables, the entry point.
//   pp_descriptors  descriptor set / binding / type / array length of every resource variable (types use the
//                   VkDescriptorType numbering, so the device side casts them directly).
//   pp_push_bytes   size of the push-constant block (Offset / ArrayStride / MatrixStride decorations).
//   pp_locations    per-location numeric kind of the user Input (vertex attributes) or Output (colour attachments)
//                   variables of the entry point.
//   pp_emit_vs      a minimal vertex shader for a fragment module: one Output per user Input of the fragment entry
//                   (same type tree, Location / Component / interpolation decorations copied), ClipDistance /
//                   CullDistance inputs mirrored as builtins, gl_Position; every output stores OpConstantNull.
// Anything these do not understand is reported as a reason string, never guessed; the device side then reports the
// segment as skipped with that reason instead of handing the driver a layout it made up.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PP_NONE 0xFFFFFFFFu
enum { PP_F_BLOCK = 1, PP_F_BUFFERBLOCK = 2, PP_F_FLAT = 4, PP_F_NOPERSP = 8, PP_F_CENTROID = 16, PP_F_SAMPLE = 32 };

struct pp_mod {
    const uint32_t *w;
    uint32_t nw, bound;
    uint32_t *def;                       // id -> word offset of its defining instruction (types, constants, variables)
    uint32_t *set, *binding, *location, *component, *builtin, *stride, *index, *flags;
    uint32_t model, entry;               // execution model; word offset of OpEntryPoint (0: none)
    uint32_t anno0, anno1;               // word range holding the annotation instructions seen (OpDecorate / OpMemberDecorate)
    uint32_t *vars; uint32_t nvars;      // global OpVariable ids
};

static void pp_free(struct pp_mod *m) {
    free(m->def); free(m->set); free(m->binding); free(m->location); free(m->component);
    free(m->builtin); free(m->stride); free(m->index); free(m->flags); free(m->vars);
    memset(m, 0, sizeof *m);
}

static const uint32_t *pp_ins(const struct pp_mod *m, uint32_t id) {
    return id && id < m->bound && m->def[id] ? m->w + m->def[id] : NULL;
}
static uint32_t pp_op(const struct pp_mod *m, uint32_t id) {
    const uint32_t *q = pp_ins(m, id);
    return q ? q[0] & 65535 : 0;
}

// NULL on success, else the reason.
static const char *pp_parse(struct pp_mod *m, const uint32_t *w, uint32_t nw) {
    memset(m, 0, sizeof *m);
    if (nw < 5 || w[0] != 0x07230203u) return "not a SPIR-V module";
    if (!w[3] || w[3] > 4u << 20) return "id bound out of range";
    m->w = w; m->nw = nw; m->bound = w[3]; m->model = PP_NONE;
    uint32_t b = m->bound;
    m->def = calloc(b, 4); m->flags = calloc(b, 4); m->vars = calloc(b, 4);
    uint32_t **u[] = {&m->set, &m->binding, &m->location, &m->component, &m->builtin, &m->stride, &m->index};
    for (size_t i = 0; i < sizeof u / sizeof u[0]; i++) {
        *u[i] = malloc((size_t)b * 4);
        if (*u[i]) memset(*u[i], 0xFF, (size_t)b * 4);
        else return "out of memory";
    }
    if (!m->def || !m->flags || !m->vars) return "out of memory";
    int in_fn = 0;
    for (uint32_t p = 5; p < nw;) {
        uint32_t wc = w[p] >> 16, op = w[p] & 65535;
        if (!wc || wc > nw - p) return "truncated instruction";
        const uint32_t *q = w + p;
        if (op == 54) in_fn = 1;
        if (op == 15 && wc >= 4) {
            if (m->entry) return "several entry points";
            m->entry = p; m->model = q[1];
        }
        if ((op >= 19 && op <= 39) && wc >= 2 && q[1] < b) m->def[q[1]] = p;                    // types
        if (((op >= 41 && op <= 46) || (op >= 48 && op <= 52)) && wc >= 3 && q[2] < b) m->def[q[2]] = p;   // (spec) constants
        if (op == 59 && wc >= 4 && q[2] < b && !in_fn) { m->def[q[2]] = p; m->vars[m->nvars++] = q[2]; }
        if (op == 71 && wc >= 3 && q[1] < b) {   // OpDecorate target dec [value]
            if (!m->anno0) m->anno0 = p;
            m->anno1 = p + wc;
            uint32_t t = q[1], d = q[2], v = wc >= 4 ? q[3] : 0;
            switch (d) {
            case 34: m->set[t] = v; break;
            case 33: m->binding[t] = v; break;
            case 30: m->location[t] = v; break;
            case 31: m->component[t] = v; break;
            case 11: m->builtin[t] = v; break;
            case 6: m->stride[t] = v; break;      // ArrayStride
            case 32: m->index[t] = v; break;
            case 2: m->flags[t] |= PP_F_BLOCK; break;
            case 3: m->flags[t] |= PP_F_BUFFERBLOCK; break;
            case 14: m->flags[t] |= PP_F_FLAT; break;
            case 13: m->flags[t] |= PP_F_NOPERSP; break;
            case 16: m->flags[t] |= PP_F_CENTROID; break;
            case 17: m->flags[t] |= PP_F_SAMPLE; break;
            default: break;
            }
        }
        if (op == 72) { if (!m->anno0) m->anno0 = p; m->anno1 = p + wc; }
        p += wc;
    }
    if (!m->entry) return "no entry point";
    return NULL;
}

// OpMemberDecorate struct member dec -> its first literal, PP_NONE when absent; 1 for flag decorations.
static uint32_t pp_member_dec(const struct pp_mod *m, uint32_t st, uint32_t member, uint32_t dec) {
    for (uint32_t p = m->anno0; p && p < m->anno1; p += m->w[p] >> 16) {
        const uint32_t *q = m->w + p;
        if ((q[0] & 65535) == 72 && (q[0] >> 16) >= 4 && q[1] == st && q[2] == member && q[3] == dec)
            return (q[0] >> 16) >= 5 ? q[4] : 1;
    }
    return PP_NONE;
}

// Value of a 32-bit scalar integer constant (array lengths), PP_NONE otherwise. Spec constants give their default.
static uint32_t pp_const_u32(const struct pp_mod *m, uint32_t id) {
    const uint32_t *q = pp_ins(m, id);
    if (!q || ((q[0] & 65535) != 43 && (q[0] & 65535) != 50) || (q[0] >> 16) != 4) return PP_NONE;
    return q[3];
}

static uint32_t pp_pointee(const struct pp_mod *m, uint32_t var) {
    const uint32_t *v = pp_ins(m, var), *p = v ? pp_ins(m, v[1]) : NULL;
    return p && (p[0] & 65535) == 32 ? p[3] : 0;
}
static uint32_t pp_storage(const struct pp_mod *m, uint32_t var) {
    const uint32_t *v = pp_ins(m, var);
    return v ? v[3] : PP_NONE;
}

// ---------------------------------------------------------------- descriptors

enum { PP_D_SAMPLER = 0, PP_D_COMBINED = 1, PP_D_SAMPLED = 2, PP_D_STORAGE_IMAGE = 3, PP_D_UNIFORM_TEXEL = 4,
       PP_D_STORAGE_TEXEL = 5, PP_D_UNIFORM_BUFFER = 6, PP_D_STORAGE_BUFFER = 7, PP_D_INPUT_ATTACHMENT = 10 };

struct pp_desc { uint32_t set, binding, type, count; };   // count 0: runtime array

static const char *pp_desc_name(uint32_t t) {
    switch (t) {
    case PP_D_SAMPLER: return "sampler"; case PP_D_COMBINED: return "combined"; case PP_D_SAMPLED: return "sampled-image";
    case PP_D_STORAGE_IMAGE: return "storage-image"; case PP_D_UNIFORM_TEXEL: return "uniform-texel";
    case PP_D_STORAGE_TEXEL: return "storage-texel"; case PP_D_UNIFORM_BUFFER: return "uniform-buffer";
    case PP_D_STORAGE_BUFFER: return "storage-buffer"; case PP_D_INPUT_ATTACHMENT: return "input-attachment";
    default: return "?";
    }
}

// Fills d[0..*n) (deduplicated by set / binding; aliases of the same type merge to the larger count).
static const char *pp_descriptors(const struct pp_mod *m, struct pp_desc *d, uint32_t max, uint32_t *n, char *why, size_t wn) {
    *n = 0;
    for (uint32_t i = 0; i < m->nvars; i++) {
        uint32_t v = m->vars[i], sc = pp_storage(m, v), t = pp_pointee(m, v);
        if (sc != 0 && sc != 2 && sc != 12) continue;   // UniformConstant / Uniform / StorageBuffer
        if (m->set[v] == PP_NONE && m->binding[v] == PP_NONE) {
            if (sc == 0 && (pp_op(m, t) == 25 || pp_op(m, t) == 26 || pp_op(m, t) == 27 || pp_op(m, t) == 28 || pp_op(m, t) == 29))
                { snprintf(why, wn, "resource variable %u without DescriptorSet / Binding", v); return why; }
            continue;
        }
        uint32_t count = 1, guard = 0;
        if (pp_op(m, t) == 28) {
            count = pp_const_u32(m, pp_ins(m, t)[3]);
            if (count == PP_NONE) { snprintf(why, wn, "descriptor array %u: length is not a 32-bit constant", v); return why; }
            t = pp_ins(m, t)[2];
        } else if (pp_op(m, t) == 29) {
            count = 0; t = pp_ins(m, t)[2];
        }
        while (pp_op(m, t) == 28 && ++guard < 8) t = pp_ins(m, t)[2];
        if (guard) { snprintf(why, wn, "descriptor %u: arrays of arrays", v); return why; }
        const uint32_t *ti = pp_ins(m, t);
        uint32_t op = ti ? ti[0] & 65535 : 0, type;
        if (sc == 12) type = PP_D_STORAGE_BUFFER;
        else if (sc == 2) {
            if (op != 30) { snprintf(why, wn, "Uniform variable %u is not a struct", v); return why; }
            type = m->flags[t] & PP_F_BUFFERBLOCK ? PP_D_STORAGE_BUFFER : m->flags[t] & PP_F_BLOCK ? PP_D_UNIFORM_BUFFER : PP_NONE;
            if (type == PP_NONE) { snprintf(why, wn, "Uniform struct %u has neither Block nor BufferBlock", t); return why; }
        } else if (op == 26) type = PP_D_SAMPLER;
        else if (op == 27) {
            const uint32_t *img = pp_ins(m, ti[2]);
            type = img && img[3] == 5 ? PP_D_UNIFORM_TEXEL : PP_D_COMBINED;   // Dim Buffer through a sampled image is not legal Vulkan; keep the texel kind
        } else if (op == 25) {
            uint32_t dim = ti[3], sampled = ti[7];
            if (dim == 6) type = PP_D_INPUT_ATTACHMENT;
            else if (dim == 5) type = sampled == 2 ? PP_D_STORAGE_TEXEL : PP_D_UNIFORM_TEXEL;
            else if (sampled == 1) type = PP_D_SAMPLED;
            else if (sampled == 2) type = PP_D_STORAGE_IMAGE;
            else { snprintf(why, wn, "image %u: Sampled=%u is not 1 or 2", t, sampled); return why; }
        } else { snprintf(why, wn, "UniformConstant variable %u of type opcode %u", v, op); return why; }
        uint32_t set = m->set[v] == PP_NONE ? 0 : m->set[v], binding = m->binding[v] == PP_NONE ? 0 : m->binding[v];
        uint32_t k;
        for (k = 0; k < *n; k++) if (d[k].set == set && d[k].binding == binding) break;
        if (k < *n) {
            if (d[k].type != type) {
                snprintf(why, wn, "set %u binding %u aliased as %s and %s", set, binding, pp_desc_name(d[k].type), pp_desc_name(type));
                return why;
            }
            if (d[k].count && (!count || count > d[k].count)) d[k].count = count;
            continue;
        }
        if (*n == max) { snprintf(why, wn, "more than %u descriptor bindings", max); return why; }
        d[(*n)++] = (struct pp_desc){set, binding, type, count};
    }
    return NULL;
}

// ---------------------------------------------------------------- push constants

// Byte size of type t laid out with explicit offsets; mstride: MatrixStride of the enclosing member (PP_NONE: tight).
static uint32_t pp_size(const struct pp_mod *m, uint32_t t, uint32_t mstride, int depth) {
    const uint32_t *q = pp_ins(m, t);
    if (!q || depth > 16) return PP_NONE;
    switch (q[0] & 65535) {
    case 20: return 4;
    case 21: case 22: return q[2] / 8;
    case 23: { uint32_t c = pp_size(m, q[2], PP_NONE, depth + 1); return c == PP_NONE ? c : c * q[3]; }
    case 24: {
        uint32_t c = mstride != PP_NONE ? mstride : pp_size(m, q[2], PP_NONE, depth + 1);
        return c == PP_NONE ? c : c * q[3];
    }
    case 28: {
        uint32_t len = pp_const_u32(m, q[3]), es = m->stride[t] != PP_NONE ? m->stride[t] : pp_size(m, q[2], mstride, depth + 1);
        return len == PP_NONE || es == PP_NONE ? PP_NONE : len * es;
    }
    case 30: {
        uint32_t end = 0, nm = (q[0] >> 16) - 2;
        for (uint32_t i = 0; i < nm; i++) {
            uint32_t off = pp_member_dec(m, t, i, 35), sz = pp_size(m, q[2 + i], pp_member_dec(m, t, i, 7), depth + 1);
            if (off == PP_NONE || sz == PP_NONE) return PP_NONE;
            if (off + sz > end) end = off + sz;
        }
        return end;
    }
    default: return PP_NONE;
    }
}

// 0 when there is no push-constant block; PP_NONE when its size cannot be computed.
static uint32_t pp_push_bytes(const struct pp_mod *m) {
    uint32_t best = 0;
    for (uint32_t i = 0; i < m->nvars; i++) {
        uint32_t v = m->vars[i];
        if (pp_storage(m, v) != 9) continue;
        uint32_t s = pp_size(m, pp_pointee(m, v), PP_NONE, 0);
        if (s == PP_NONE) return PP_NONE;
        if (s > best) best = s;
    }
    return (best + 3) & ~3u;
}

// ---------------------------------------------------------------- interface locations

enum { PP_K_FLOAT = 1, PP_K_SINT, PP_K_UINT };
struct pp_loc { uint8_t kind, width, comps, used, dual; uint32_t index; };
#define PP_MAX_LOC 64

static int pp_entry_has(const struct pp_mod *m, uint32_t id) {
    const uint32_t *q = m->w + m->entry;
    uint32_t wc = q[0] >> 16, k = 3;
    while (k < wc && memchr(q + k, 0, 4) == NULL) k++;
    for (k++; k < wc; k++) if (q[k] == id) return 1;
    return 0;
}

static const char *pp_loc_fill(const struct pp_mod *m, uint32_t t, uint32_t *loc, uint32_t index, struct pp_loc *out,
                               char *why, size_t wn, int depth) {
    const uint32_t *q = pp_ins(m, t);
    uint32_t op = q ? q[0] & 65535 : 0;
    if (depth > 8) { snprintf(why, wn, "interface type nesting too deep"); return why; }
    if (op == 28) {
        uint32_t len = pp_const_u32(m, q[3]);
        if (len == PP_NONE || len > PP_MAX_LOC) { snprintf(why, wn, "interface array length not a small constant"); return why; }
        for (uint32_t i = 0; i < len; i++)
            if (pp_loc_fill(m, q[2], loc, index, out, why, wn, depth + 1)) return why;
        return NULL;
    }
    if (op == 24) {
        for (uint32_t i = 0; i < q[3]; i++)
            if (pp_loc_fill(m, q[2], loc, index, out, why, wn, depth + 1)) return why;
        return NULL;
    }
    uint32_t comps = 1, s = t;
    if (op == 23) { comps = q[3]; s = q[2]; }
    const uint32_t *sq = pp_ins(m, s);
    uint32_t sop = sq ? sq[0] & 65535 : 0;
    if (sop != 21 && sop != 22) { snprintf(why, wn, "interface type opcode %u not handled", op); return why; }
    if (sq[2] != 32) { snprintf(why, wn, "%u-bit interface variable not handled", sq[2]); return why; }
    if (*loc >= PP_MAX_LOC) { snprintf(why, wn, "location %u out of range", *loc); return why; }
    struct pp_loc *l = &out[*loc];
    if (l->used) {   // dual-source blending: the same location again with another Index
        if (l->index == index) { snprintf(why, wn, "location %u used twice", *loc); return why; }
        l->dual = 1;
        (*loc)++;
        return NULL;
    }
    *l = (struct pp_loc){.kind = sop == 22 ? PP_K_FLOAT : sq[3] ? PP_K_SINT : PP_K_UINT, .width = 32, .comps = (uint8_t)comps,
                         .used = 1, .index = index};
    (*loc)++;
    return NULL;
}

// User (non-builtin) variables of the entry with storage class sc (1 Input / 3 Output), by location; *nloc = max location + 1.
static const char *pp_locations(const struct pp_mod *m, uint32_t sc, struct pp_loc *out, uint32_t *nloc, char *why, size_t wn) {
    memset(out, 0, sizeof(struct pp_loc) * PP_MAX_LOC);
    *nloc = 0;
    for (uint32_t i = 0; i < m->nvars; i++) {
        uint32_t v = m->vars[i];
        if (pp_storage(m, v) != sc || !pp_entry_has(m, v) || m->builtin[v] != PP_NONE) continue;
        uint32_t t = pp_pointee(m, v);
        if (pp_op(m, t) == 30) {
            if (pp_member_dec(m, t, 0, 11) != PP_NONE) continue;   // builtin block (gl_PerVertex)
            snprintf(why, wn, "interface block variable %u not handled for this stage", v);
            return why;
        }
        if (m->location[v] == PP_NONE) { snprintf(why, wn, "interface variable %u without Location", v); return why; }
        if (m->component[v] != PP_NONE && m->component[v] != 0) { snprintf(why, wn, "interface variable %u with Component %u", v, m->component[v]); return why; }
        uint32_t loc = m->location[v];
        if (pp_loc_fill(m, t, &loc, m->index[v] == PP_NONE ? 0 : m->index[v], out, why, wn, 0)) return why;
        if (loc > *nloc) *nloc = loc;
    }
    return NULL;
}

// ---------------------------------------------------------------- minimal vertex shader for a fragment module

struct pp_buf { uint32_t *w; uint32_t n, cap; int oom; };
static void pp_put(struct pp_buf *b, uint32_t v) {
    if (b->n == b->cap) {
        uint32_t nc = b->cap ? b->cap * 2 : 256;
        uint32_t *nw = realloc(b->w, (size_t)nc * 4);
        if (!nw) { b->oom = 1; return; }
        b->w = nw; b->cap = nc;
    }
    b->w[b->n++] = v;
}
static void pp_inst(struct pp_buf *b, uint32_t op, const uint32_t *a, uint32_t na) {
    pp_put(b, (na + 1) << 16 | op);
    for (uint32_t i = 0; i < na; i++) pp_put(b, a[i]);
}

struct pp_dedup { uint32_t op, n, a[6], id; };
struct pp_emit {
    const struct pp_mod *f;
    uint32_t next, *map, caps;    // caps: bit i = capability in pp_cap_list[i]
    struct pp_buf deco, types, fn;
    struct pp_dedup dd[128]; uint32_t ndd;
    char *why; size_t wn;
};
static const uint32_t pp_cap_list[] = {1 /*Shader*/, 10 /*Float64*/, 11 /*Int64*/, 35 /*SampleRateShading*/,
                                       32 /*ClipDistance*/, 33 /*CullDistance*/};
static void pp_cap(struct pp_emit *e, uint32_t cap) {
    for (uint32_t i = 0; i < sizeof pp_cap_list / sizeof pp_cap_list[0]; i++) if (pp_cap_list[i] == cap) e->caps |= 1u << i;
}

// A non-aggregate type or constant: reuse the identical earlier one (SPIR-V forbids duplicate non-aggregate types).
// a = operands without the result id; for constants the result type is a[0] and the id goes second.
static uint32_t pp_dedup_emit(struct pp_emit *e, uint32_t op, const uint32_t *a, uint32_t n, int is_const) {
    for (uint32_t i = 0; i < e->ndd; i++)
        if (e->dd[i].op == op && e->dd[i].n == n && !memcmp(e->dd[i].a, a, n * 4)) return e->dd[i].id;
    if (e->ndd == 128 || n > 6) { snprintf(e->why, e->wn, "emitter table full"); return 0; }
    uint32_t id = e->next++, o[8], k = 0;
    if (is_const) { o[k++] = a[0]; o[k++] = id; for (uint32_t i = 1; i < n; i++) o[k++] = a[i]; }
    else { o[k++] = id; for (uint32_t i = 0; i < n; i++) o[k++] = a[i]; }
    pp_inst(&e->types, op, o, k);
    struct pp_dedup *d = &e->dd[e->ndd++];
    d->op = op; d->n = n; memcpy(d->a, a, n * 4); d->id = id;
    return id;
}

static const uint32_t pp_io_decos[] = {30 /*Location*/, 31 /*Component*/, 14 /*Flat*/, 13 /*NoPerspective*/,
                                       16 /*Centroid*/, 17 /*Sample*/};

static uint32_t pp_copy_type(struct pp_emit *e, uint32_t t, int depth) {
    const struct pp_mod *f = e->f;
    if (t < f->bound && e->map[t]) return e->map[t];
    const uint32_t *q = pp_ins(f, t);
    if (!q || depth > 12) { snprintf(e->why, e->wn, "interface type %u unresolvable", t); return 0; }
    uint32_t op = q[0] & 65535, wc = q[0] >> 16, r = 0, a[4];
    switch (op) {
    case 21: case 22:
        if (q[2] == 64) pp_cap(e, op == 21 ? 11 : 10);
        else if (q[2] != 32) { snprintf(e->why, e->wn, "%u-bit interface type not handled", q[2]); return 0; }
        a[0] = q[2]; if (op == 21) a[1] = q[3];
        r = pp_dedup_emit(e, op, a, op == 21 ? 2 : 1, 0);
        break;
    case 23: case 24:
        if (!(a[0] = pp_copy_type(e, q[2], depth + 1))) return 0;
        a[1] = q[3];
        r = pp_dedup_emit(e, op, a, 2, 0);
        break;
    case 28: {
        uint32_t len = pp_const_u32(f, q[3]), u32[2] = {32, 0};
        if (len == PP_NONE) { snprintf(e->why, e->wn, "interface array length is not a constant"); return 0; }
        if (!(a[0] = pp_copy_type(e, q[2], depth + 1))) return 0;
        uint32_t ut = pp_dedup_emit(e, 21, u32, 2, 0), c[2] = {ut, len};
        a[1] = pp_dedup_emit(e, 43, c, 2, 1);
        r = pp_dedup_emit(e, 28, a, 2, 0);
        break;
    }
    case 30: {
        uint32_t nm = wc - 2, *mem = malloc((size_t)(nm ? nm : 1) * 4);
        if (!mem) { snprintf(e->why, e->wn, "out of memory"); return 0; }
        for (uint32_t i = 0; i < nm; i++)
            if (!(mem[i] = pp_copy_type(e, q[2 + i], depth + 1))) { free(mem); return 0; }
        r = e->next++;
        pp_put(&e->types, (nm + 2) << 16 | 30); pp_put(&e->types, r);
        for (uint32_t i = 0; i < nm; i++) pp_put(&e->types, mem[i]);
        free(mem);
        if (f->flags[t] & PP_F_BLOCK) { uint32_t d[2] = {r, 2}; pp_inst(&e->deco, 71, d, 2); }
        for (uint32_t i = 0; i < nm; i++) {
            uint32_t bi = pp_member_dec(f, t, i, 11);
            if (bi != PP_NONE) { snprintf(e->why, e->wn, "builtin member in a fragment input block"); return 0; }
            for (uint32_t k = 0; k < sizeof pp_io_decos / sizeof pp_io_decos[0]; k++) {
                uint32_t dv = pp_member_dec(f, t, i, pp_io_decos[k]);
                if (dv == PP_NONE) continue;
                if (pp_io_decos[k] == 17) pp_cap(e, 35);
                uint32_t d[4] = {r, i, pp_io_decos[k], dv};
                pp_inst(&e->deco, 72, d, pp_io_decos[k] == 30 || pp_io_decos[k] == 31 ? 4 : 3);
            }
        }
        break;
    }
    default:
        snprintf(e->why, e->wn, "interface type opcode %u not handled", op);
        return 0;
    }
    if (r && t < f->bound) e->map[t] = r;
    return r;
}

// Output variable of (copied) type t; returns its id and records it for the entry interface and the null store.
static uint32_t pp_out_var(struct pp_emit *e, uint32_t t, uint32_t *iface, uint32_t *niface, uint32_t *stores) {
    uint32_t pa[2] = {3, t}, ptr = pp_dedup_emit(e, 32, pa, 2, 0), v = e->next++;
    uint32_t va[3] = {ptr, v, 3};
    pp_inst(&e->types, 59, va, 3);
    uint32_t na[1] = {t}, null = pp_dedup_emit(e, 46, na, 1, 1);
    stores[2 * *niface] = v; stores[2 * *niface + 1] = null;
    iface[(*niface)++] = v;
    return v;
}

// SPIR-V 1.0 vertex module whose outputs mirror the user inputs of fragment module f. *out is malloc'd.
static const char *pp_emit_vs(const struct pp_mod *f, uint32_t **out, uint32_t *onw, char *why, size_t wn) {
    *out = NULL; *onw = 0;
    if (f->model != 4) { snprintf(why, wn, "not a fragment module"); return why; }
    struct pp_emit e = {.f = f, .next = 1, .why = why, .wn = wn};
    why[0] = 0;
    e.map = calloc(f->bound, 4);
    uint32_t *iface = calloc((size_t)f->nvars + 1, 4), *stores = calloc(((size_t)f->nvars + 1) * 2, 4), niface = 0;
    if (!e.map || !iface || !stores) { snprintf(why, wn, "out of memory"); goto fail; }
    pp_cap(&e, 1);
    uint32_t fn_id = e.next++;
    for (uint32_t i = 0; i < f->nvars; i++) {
        uint32_t v = f->vars[i];
        if (pp_storage(f, v) != 1 || !pp_entry_has(f, v)) continue;
        uint32_t bi = f->builtin[v];
        if (bi != PP_NONE && bi != 3 && bi != 4) continue;   // FragCoord, FrontFacing, ...: fixed function, not ours to write
        uint32_t t = pp_copy_type(&e, pp_pointee(f, v), 0);
        if (!t) goto fail;
        uint32_t nv = pp_out_var(&e, t, iface, &niface, stores);
        if (bi != PP_NONE) {
            pp_cap(&e, bi == 3 ? 32 : 33);
            uint32_t d[3] = {nv, 11, bi};
            pp_inst(&e.deco, 71, d, 3);
            continue;
        }
        for (uint32_t k = 0; k < sizeof pp_io_decos / sizeof pp_io_decos[0]; k++) {
            uint32_t dec = pp_io_decos[k], dv;
            if (dec == 30) dv = f->location[v];
            else if (dec == 31) dv = f->component[v];
            else dv = (f->flags[v] & (dec == 14 ? PP_F_FLAT : dec == 13 ? PP_F_NOPERSP : dec == 16 ? PP_F_CENTROID : PP_F_SAMPLE)) ? 1 : PP_NONE;
            if (dv == PP_NONE) continue;
            if (dec == 17) pp_cap(&e, 35);
            uint32_t d[3] = {nv, dec, dv};
            pp_inst(&e.deco, 71, d, dec == 30 || dec == 31 ? 3 : 2);
        }
    }
    {   // gl_Position
        uint32_t f32a[1] = {32}, f32 = pp_dedup_emit(&e, 22, f32a, 1, 0), v4a[2] = {f32, 4}, v4 = pp_dedup_emit(&e, 23, v4a, 2, 0);
        uint32_t pos = pp_out_var(&e, v4, iface, &niface, stores), d[3] = {pos, 11, 0};
        pp_inst(&e.deco, 71, d, 3);
    }
    uint32_t voida[1] = {0}, vt = pp_dedup_emit(&e, 19, voida, 0, 0), fa[1] = {vt}, ft = pp_dedup_emit(&e, 33, fa, 1, 0);
    if (why[0]) goto fail;
    {
        uint32_t a[4] = {vt, fn_id, 0, ft};
        pp_inst(&e.fn, 54, a, 4);
        uint32_t lbl = e.next++;
        pp_inst(&e.fn, 248, &lbl, 1);
        for (uint32_t i = 0; i < niface; i++) pp_inst(&e.fn, 62, stores + 2 * i, 2);
        pp_inst(&e.fn, 253, NULL, 0);
        pp_inst(&e.fn, 56, NULL, 0);
    }
    struct pp_buf o = {0};
    uint32_t hdr[5] = {0x07230203u, 0x00010000u, 0, e.next, 0};
    for (int i = 0; i < 5; i++) pp_put(&o, hdr[i]);
    for (uint32_t i = 0; i < sizeof pp_cap_list / sizeof pp_cap_list[0]; i++)
        if (e.caps & 1u << i) pp_inst(&o, 17, &pp_cap_list[i], 1);
    uint32_t mm[2] = {0, 1};
    pp_inst(&o, 14, mm, 2);
    pp_put(&o, (3 + 2 + niface) << 16 | 15); pp_put(&o, 0); pp_put(&o, fn_id);
    pp_put(&o, 0x6e69616du); pp_put(&o, 0);   // "main"
    for (uint32_t i = 0; i < niface; i++) pp_put(&o, iface[i]);
    for (uint32_t i = 0; i < e.deco.n; i++) pp_put(&o, e.deco.w[i]);
    for (uint32_t i = 0; i < e.types.n; i++) pp_put(&o, e.types.w[i]);
    for (uint32_t i = 0; i < e.fn.n; i++) pp_put(&o, e.fn.w[i]);
    if (o.oom || e.deco.oom || e.types.oom || e.fn.oom) { free(o.w); snprintf(why, wn, "out of memory"); goto fail; }
    *out = o.w; *onw = o.n;
    free(e.map); free(iface); free(stores); free(e.deco.w); free(e.types.w); free(e.fn.w);
    return NULL;
fail:
    if (!why[0]) snprintf(why, wn, "emitter failed");
    free(e.map); free(iface); free(stores); free(e.deco.w); free(e.types.w); free(e.fn.w);
    return why;
}
