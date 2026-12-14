// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Vulkan lowering: subgroup operations in a stage the device does not list in
// VkPhysicalDeviceSubgroupProperties::supportedStages.
//
// The shader generator emits one SPIR-V per program for every device (the offline library uses frozen translation
// capabilities), and it uses subgroup operations in the vertex / domain stages (emulated lane id, SHFL, VOTE) and in
// the fragment stage. Vulkan forbids subgroup-scope group operations in a stage missing from supportedStages; Adreno
// 7xx / 8xx report 48 (fragment + compute only), Huawei Maleoon 32 (compute only). Such a module is rewritten here,
// on the device, with that device's own mask, to single-lane semantics: the invocation is a subgroup of one.
//   Elect / AllEqual -> true; All / Any -> own predicate; Broadcast / BroadcastFirst / Shuffle* -> own value;
//   Ballot -> uvec4(pred ? 1 : 0, 0, 0, 0); reductions and inclusive scans -> own value; exclusive scans -> identity
//   (only the operations whose identity is zero); SubgroupLocalInvocationId -> 0; Eq / Ge / Le mask -> bit 0 set;
//   Gt / Lt mask -> 0. The GroupNonUniform* capabilities are dropped with them.
// Same handling as the Eden emulator's commit a594c8d60e (per-stage supportedStages, single-lane fallback); the code here
// is written from the Vulkan / SPIR-V specifications, nothing is copied.
// Anything else (other group operations, SubgroupSize / SubgroupId builtins, a builtin pointer passed on (store, copy,
// call, phi, select, atomic, ExtInst) or chained with a non-constant index, several entry points) -> unchanged,
// status NVK_SG_UNSUPPORTED.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { NVK_SG_UNCHANGED = 0, NVK_SG_REWRITTEN = 1, NVK_SG_UNSUPPORTED = -1 };

// VkShaderStageFlagBits of a SPIR-V execution model; 0 for models this lowering does not handle.
static uint32_t nvk_sg_stage_bit(uint32_t model) {
    return model <= 5 ? 1u << model : 0;   // Vertex 1, TessControl 2, TessEval 4, Geometry 8, Fragment 16, GLCompute 32
}

// Exclusive-scan identity is the null constant (0 / 0.0 / false) for these operations.
static int nvk_sg_null_identity(uint32_t op) {
    return op == 349 || op == 350 || op == 357 || op == 360 || op == 361 || op == 363 || op == 364;
}

enum { NVK_SG_K_LANE = 1, NVK_SG_K_ONEMASK, NVK_SG_K_ZEROMASK, NVK_SG_K_ONE, NVK_SG_K_ZERO };

struct nvk_sg_const { uint32_t type, null_id, true_id, one_id, vec1_id; };

struct nvk_sg {
    const uint32_t *w; uint32_t bound, next;
    uint32_t *def;     // id -> offset of its defining type / constant instruction
    uint8_t *kind;     // id -> NVK_SG_K_* for a subgroup builtin variable or an access chain into one
    struct nvk_sg_const c[16]; int nc;
};

static struct nvk_sg_const *nvk_sg_type(struct nvk_sg *s, uint32_t type) {
    for (int i = 0; i < s->nc; i++) if (s->c[i].type == type) return &s->c[i];
    if (s->nc == 16) return NULL;
    s->c[s->nc] = (struct nvk_sg_const){.type = type};
    return &s->c[s->nc++];
}
// Reserve the ids the rewrite will reference (pass 1); emitted before the first function (pass 2).
static uint32_t nvk_sg_null(struct nvk_sg *s, uint32_t type) {
    struct nvk_sg_const *t = nvk_sg_type(s, type);
    if (!t) return 0;
    if (!t->null_id) t->null_id = s->next++;
    return t->null_id;
}
static uint32_t nvk_sg_true(struct nvk_sg *s, uint32_t type) {
    if (!type || type >= s->bound || !s->def[type] || (s->w[s->def[type]] & 65535) != 20) return 0;   // OpTypeBool
    struct nvk_sg_const *t = nvk_sg_type(s, type);
    if (!t) return 0;
    if (!t->true_id) t->true_id = s->next++;
    return t->true_id;
}
static int nvk_sg_int32(struct nvk_sg *s, uint32_t type) {
    return type && type < s->bound && s->def[type] && (s->w[s->def[type]] & 65535) == 21 && s->w[s->def[type] + 2] == 32;
}
static uint32_t nvk_sg_one(struct nvk_sg *s, uint32_t type) {
    if (!nvk_sg_int32(s, type)) return 0;
    struct nvk_sg_const *t = nvk_sg_type(s, type);
    if (!t) return 0;
    if (!t->one_id) t->one_id = s->next++;
    return t->one_id;
}
// 4-component vector of 32-bit integers -> its component type, else 0.
static uint32_t nvk_sg_uvec4(struct nvk_sg *s, uint32_t type) {
    if (!type || type >= s->bound || !s->def[type]) return 0;
    const uint32_t *t = s->w + s->def[type];
    return (t[0] & 65535) == 23 && t[3] == 4 && nvk_sg_int32(s, t[2]) ? t[2] : 0;
}
static uint32_t nvk_sg_vec1(struct nvk_sg *s, uint32_t type) {
    uint32_t comp = nvk_sg_uvec4(s, type);
    if (!comp || !nvk_sg_one(s, comp) || !nvk_sg_null(s, comp)) return 0;
    struct nvk_sg_const *t = nvk_sg_type(s, type);
    if (!t) return 0;
    if (!t->vec1_id) t->vec1_id = s->next++;
    return t->vec1_id;
}

static int nvk_sg_builtin_kind(uint32_t b) {
    switch (b) {
    case 41: return NVK_SG_K_LANE;                                   // SubgroupLocalInvocationId
    case 4416: case 4417: case 4419: return NVK_SG_K_ONEMASK;        // Eq / Ge / Le mask
    case 4418: case 4420: return NVK_SG_K_ZEROMASK;                  // Gt / Lt mask
    case 36: case 37: case 40: return -1;                            // SubgroupSize / MaxSize / Id: not emitted, not lowered
    default: return 0;
    }
}

// Does q use a builtin variable / chain into one as a pointer, other than OpLoad and OpAccessChain (handled by the caller)?
// Only the operand positions where SPIR-V accepts a pointer are looked at, so literal operands that happen to equal the
// variable id (a capability number, a member offset, a constant's value: seen in a real offline library) do not count.
static int nvk_sg_pointer_use(const struct nvk_sg *s, const uint32_t *q) {
    uint32_t wc = q[0] >> 16, op = q[0] & 65535, from = 0, to = 0, step = 1;
#define NVK_SG_IS(i) ((i) < wc && q[i] < s->bound && s->kind[q[i]])
    switch (op) {
    case 62: case 63: case 64: return NVK_SG_IS(1) || NVK_SG_IS(2);              // OpStore / OpCopyMemory / OpCopyMemorySized
    case 67: case 70: return NVK_SG_IS(3);                                       // OpPtrAccessChain / OpInBoundsPtrAccessChain
    case 83: case 401: case 402: case 403: return NVK_SG_IS(3) || NVK_SG_IS(4);  // OpCopyObject / OpPtrEqual / NotEqual / Diff
    case 169: return NVK_SG_IS(4) || NVK_SG_IS(5);                               // OpSelect
    case 57: from = 4; to = wc; break;                                           // OpFunctionCall arguments
    case 12: from = 5; to = wc; break;                                           // OpExtInst arguments (InterpolateAt* take pointers)
    case 245: from = 3; to = wc; step = 2; break;                                // OpPhi values
    default:
        if (op >= 227 && op <= 242) return NVK_SG_IS(3);                         // OpAtomic*: pointer
        return 0;
    }
    for (uint32_t i = from; i < to; i += step)
        if (NVK_SG_IS(i)) return 1;
    return 0;
#undef NVK_SG_IS
}

// Replacement constant for a load of a builtin / chain of kind k with result type rt.
static uint32_t nvk_sg_load_const(struct nvk_sg *s, int k, uint32_t rt) {
    switch (k) {
    case NVK_SG_K_LANE: case NVK_SG_K_ZEROMASK: case NVK_SG_K_ZERO: return nvk_sg_null(s, rt);
    case NVK_SG_K_ONEMASK: return nvk_sg_vec1(s, rt);
    case NVK_SG_K_ONE: return nvk_sg_one(s, rt);
    default: return 0;
    }
}

// Lowered form of a group operation at q (pass 1: validate and reserve; pass 2: write into o, return words written).
// Returns -1 when the operation is not lowered.
static int nvk_sg_group(struct nvk_sg *s, const uint32_t *q, uint32_t *o) {
    uint32_t op = q[0] & 65535, wc = q[0] >> 16, rt = wc > 2 ? q[1] : 0, id = wc > 2 ? q[2] : 0, src = 0;
    if (wc < 4) return -1;
    switch (op) {
    case 333: case 336:   // Elect / AllEqual
        src = nvk_sg_true(s, rt); break;
    case 334: case 335: case 338:   // All / Any / BroadcastFirst
        if (wc != 5) return -1;
        src = q[4]; break;
    case 337: case 345: case 346: case 347: case 348:   // Broadcast / Shuffle / Xor / Up / Down
        if (wc != 6) return -1;
        src = q[4]; break;
    case 339: {   // Ballot: OpSelect comp t pred 1 0 ; OpCompositeConstruct rt id t 0 0 0
        uint32_t comp = nvk_sg_uvec4(s, rt), one = comp ? nvk_sg_one(s, comp) : 0, zero = comp ? nvk_sg_null(s, comp) : 0;
        if (wc != 5 || !one || !zero) return -1;
        if (o) {
            uint32_t t = s->next++;
            o[0] = 6u << 16 | 169; o[1] = comp; o[2] = t; o[3] = q[4]; o[4] = one; o[5] = zero;
            o[6] = 7u << 16 | 80; o[7] = rt; o[8] = id; o[9] = t; o[10] = zero; o[11] = zero; o[12] = zero;
        } else {
            s->next++;
        }
        return 13;
    }
    default:
        if (op < 349 || op > 364 || wc < 6) return -1;
        if (q[4] == 0 || q[4] == 1 || q[4] == 3) src = q[5];            // Reduce / InclusiveScan / ClusteredReduce
        else if (q[4] == 2 && nvk_sg_null_identity(op)) src = nvk_sg_null(s, rt);   // ExclusiveScan
        else return -1;
    }
    if (!src) return -1;
    if (o) { o[0] = 4u << 16 | 83; o[1] = rt; o[2] = id; o[3] = src; }   // OpCopyObject
    return 4;
}

// NULL: unchanged (stage supported, nothing to lower, unsupported construct, or allocation failure); *status says
// which. Input is never modified. *count = lowered operations + lowered builtin loads.
static uint32_t *nvn_vk_subgroup_stage(const uint32_t *w, uint32_t nw, uint32_t supported, uint32_t *onw,
                                       uint32_t *count, int *status) {
    *onw = nw; *count = 0; *status = NVK_SG_UNCHANGED;
    if (!w || nw < 5 || w[0] != 0x07230203 || !w[3] || w[3] > 1048576) return NULL;
    struct nvk_sg s = {.w = w, .bound = w[3], .next = w[3]};
    uint32_t entries = 0, model = 0, groups = 0, ballots = 0, first_fn = 0, loads = 0;
    int bad = 0;
    s.def = calloc(s.bound, sizeof *s.def);
    s.kind = calloc(s.bound, 1);
    uint32_t *out = NULL;
    if (!s.def || !s.kind) goto done;
    // Pass 0: shape, types, constants, entry point, builtin decorations, access chains into builtins.
    for (uint32_t p = 5; p < nw;) {
        uint32_t wc = w[p] >> 16, op = w[p] & 65535;
        if (!wc || wc > nw - p) goto done;
        const uint32_t *q = w + p;
        if (((op >= 19 && op <= 39) || (op >= 41 && op <= 46)) && wc >= 2) {   // types (result id in word 1), constants (word 2)
            uint32_t r = op <= 39 ? q[1] : (wc >= 3 ? q[2] : 0);
            if (r && r < s.bound) s.def[r] = p;
        }
        if (op == 15 && wc >= 3) { entries++; model = q[1]; }
        if (op == 54 && !first_fn) first_fn = p;
        if (op == 71 && wc >= 4 && q[2] == 11 && q[1] < s.bound) {   // OpDecorate id BuiltIn b
            int k = nvk_sg_builtin_kind(q[3]);
            if (k < 0) bad = 1; else if (k) s.kind[q[1]] = (uint8_t)k;
        }
        if (op == 72 && wc >= 5 && q[3] == 11 && nvk_sg_builtin_kind(q[4])) bad = 1;   // subgroup builtin as a block member
        if ((op >= 333 && op <= 366) || op == 4431 || op == 5110 || op == 5111 || op == 5296) groups++;
        p += wc;
    }
    if (entries != 1 || !first_fn) { if (groups) *status = NVK_SG_UNSUPPORTED; goto done; }
    if (!nvk_sg_stage_bit(model) || (supported & nvk_sg_stage_bit(model))) goto done;
    // Pass 1: classify every use of a builtin variable; reserve replacement ids; validate the group operations.
    for (uint32_t p = 5; p < nw; p += w[p] >> 16) {
        const uint32_t *q = w + p; uint32_t wc = q[0] >> 16, op = q[0] & 65535;
        if (op == 65 || op == 66) {   // OpAccessChain / OpInBoundsAccessChain rt id base idx...
            if (wc >= 4 && q[3] < s.bound && s.kind[q[3]]) {
                int k = s.kind[q[3]];
                uint32_t i = wc == 5 && q[4] < s.bound && s.def[q[4]] ? s.def[q[4]] : 0;
                if (k == NVK_SG_K_LANE || !i || (w[i] & 65535) != 43 || (w[i] >> 16) != 4 || q[2] >= s.bound) { bad = 1; continue; }
                s.kind[q[2]] = (uint8_t)(k == NVK_SG_K_ONEMASK && w[i + 3] == 0 ? NVK_SG_K_ONE : NVK_SG_K_ZERO);
                continue;
            }
        }
        if (op == 61 && wc == 4 && q[3] < s.bound && s.kind[q[3]]) {   // OpLoad rt id ptr
            if (!nvk_sg_load_const(&s, s.kind[q[3]], q[1])) bad = 1;
            loads++;
            continue;
        }
        if ((op >= 333 && op <= 366) || op == 4431 || op == 5110 || op == 5111 || op == 5296) {
            int n = nvk_sg_group(&s, q, NULL);
            if (n < 0) bad = 1;
            if (op == 339) ballots++;
            continue;
        }
        if (nvk_sg_pointer_use(&s, q)) bad = 1;   // the builtin / chain pointer used other than by OpLoad / constant-index chain
    }
    if (bad) { *status = NVK_SG_UNSUPPORTED; goto done; }
    if (!groups && !loads) goto done;
    // Pass 2: write.
    size_t cap = (size_t)nw + (size_t)ballots * 8 + 16 * 17 + 8;   // constants: per type null 3 + true 3 + one 4 + vec1 7 words
    out = malloc(cap * sizeof *out);
    if (!out) goto done;
    memcpy(out, w, 5 * sizeof *out);
    uint32_t n = 5;
    s.next = w[3];
    for (int i = 0; i < s.nc; i++) {   // re-number: pass 1 reserved ids in this same order, so recompute deterministically
        struct nvk_sg_const *t = &s.c[i];
        if (t->null_id) t->null_id = s.next++;
        if (t->true_id) t->true_id = s.next++;
        if (t->one_id) t->one_id = s.next++;
        if (t->vec1_id) t->vec1_id = s.next++;
    }
    for (uint32_t p = 5; p < nw;) {
        const uint32_t *q = w + p; uint32_t wc = q[0] >> 16, op = q[0] & 65535;
        p += wc;
        if (q == w + first_fn) {   // replacement constants, before the first function (their types are all declared above)
            for (int i = 0; i < s.nc; i++) {
                struct nvk_sg_const *t = &s.c[i];
                if (t->null_id) { out[n++] = 3u << 16 | 46; out[n++] = t->type; out[n++] = t->null_id; }
                if (t->true_id) { out[n++] = 3u << 16 | 41; out[n++] = t->type; out[n++] = t->true_id; }
                if (t->one_id) { out[n++] = 4u << 16 | 43; out[n++] = t->type; out[n++] = t->one_id; out[n++] = 1; }
            }
            for (int i = 0; i < s.nc; i++) {   // composites after every scalar they use
                struct nvk_sg_const *t = &s.c[i];
                if (!t->vec1_id) continue;
                struct nvk_sg_const *c = nvk_sg_type(&s, nvk_sg_uvec4(&s, t->type));
                out[n++] = 7u << 16 | 44; out[n++] = t->type; out[n++] = t->vec1_id;
                out[n++] = c->one_id; out[n++] = c->null_id; out[n++] = c->null_id; out[n++] = c->null_id;
            }
        }
        if (op == 17 && wc == 2 && q[1] >= 61 && q[1] <= 68) continue;   // GroupNonUniform* capabilities
        if ((op == 5 || op == 71) && wc >= 2 && q[1] < s.bound && s.kind[q[1]]) continue;   // OpName / OpDecorate of a builtin / chain
        if (op == 59 && wc >= 4 && q[2] < s.bound && s.kind[q[2]]) continue;   // the builtin variable itself
        if ((op == 65 || op == 66) && wc >= 3 && q[2] < s.bound && s.kind[q[2]]) continue;   // chain into it
        if (op == 15) {   // OpEntryPoint model fn "name" interface...: drop the builtin variables from the interface
            uint32_t k = 3;
            while (k < wc && memchr(q + k, 0, 4) == NULL) k++;
            k++;
            uint32_t start = n; n++;
            for (uint32_t j = 1; j < wc; j++)
                if (j < k || !(q[j] < s.bound && s.kind[q[j]])) out[n++] = q[j];
            out[start] = (n - start) << 16 | 15;
            continue;
        }
        if (op == 61 && wc == 4 && q[3] < s.bound && s.kind[q[3]]) {
            out[n++] = 4u << 16 | 83; out[n++] = q[1]; out[n++] = q[2]; out[n++] = nvk_sg_load_const(&s, s.kind[q[3]], q[1]);
            (*count)++;
            continue;
        }
        if ((op >= 333 && op <= 366) || op == 4431 || op == 5110 || op == 5111 || op == 5296) {
            n += (uint32_t)nvk_sg_group(&s, q, out + n);
            (*count)++;
            continue;
        }
        memcpy(out + n, q, wc * sizeof *out);
        n += wc;
    }
    out[3] = s.next;
    *onw = n;
    *status = NVK_SG_REWRITTEN;
done:
    free(s.def);
    free(s.kind);
    if (*status != NVK_SG_REWRITTEN) { free(out); return NULL; }
    return out;
}
