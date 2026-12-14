// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
/* pipeprobe.c — hand every SPIR-V segment of an offline shader library to the real Vulkan driver and build a
 * pipeline from it, one segment at a time, crash-isolated.
 *
 * Purpose: prove on a device that the modules the product hands to the driver (optionally after the product's
 * subgroup-stage lowering, android/native/nvn/nvn_vk_subgroup_stage.h — included here, the same code) all build,
 * and locate "the driver crashes while building a pipeline" reports to the exact segment.
 *
 * Standalone Android aarch64 executable (NDK 29, links libvulkan), no window. Built and driven by
 * android/tools/pipeprobe.py (extract / build / run). Like capprobe, Vulkan only ever runs in forked children:
 * the parent never touches the driver, so each child starts from a clean process.
 *
 * Usage: pipeprobe [--lower device|<mask> | --no-lower] [--timeout <s>] [--per-proc <n>] <dir>
 *   <dir>         holds <16-hex key>.spv files (one SPIR-V module each)
 *   --lower       device (default): VkPhysicalDeviceSubgroupProperties.supportedStages of this device, as the
 *                 product does; <mask>: that supportedStages mask instead; --no-lower: hand the module unchanged.
 *                 Lowering runs the product's whole chain: subgroup helpers inlined first (nvn_vk_sg_inline.h), then
 *                 the subgroup-stage rewrite, so --both device on a device is "as shipped before" vs "with the fix".
 *   --timeout     per-segment limit in seconds (default 30); the child is killed and the segment reported timeout
 *   --per-proc    segments per child process (default 1: every segment in its own process with its own device).
 *                 Larger values reuse one device for speed on whole-library runs; a segment whose child crashes
 *                 or times out there is re-run alone in a fresh process and that isolated result is reported.
 *
 * Per segment: entry execution model -> optional lowering -> layout reflected from the SPIR-V (descriptor sets /
 * bindings / types / array lengths, push-constant range; pipeprobe_spv.h) -> pipeline:
 *   compute   compute pipeline;
 *   vertex    graphics pipeline with only the vertex stage and rasterizerDiscardEnable (vertex inputs get
 *             attributes of the reflected numeric type, binding 0);
 *   fragment  paired with a generated vertex shader whose outputs mirror the fragment inputs (location, type,
 *             interpolation decorations), colour attachments per fragment output location (float -> RGBA16F,
 *             int -> RGBA32I, uint -> RGBA32UI);
 *   geometry / tessellation: skipped.
 * Output (stdout, one JSON object per line):
 *   {"device":...}  once, from the first child: driver identity, supportedStages, mask used, features enabled
 *   {"key","stage","lowered","lowerStatus","outcome":"ok|error|crashed|timeout|skipped","vkResult","signal","ms",
 *    "detail"}  per segment; lowered = rewritten operations, lowerStatus 1 rewritten / 0 unchanged / -1 not
 *    lowerable (handed over unchanged, as the product does); ms = time inside the pipeline-creation call
 *   {"summary":...} at the end: outcome counts overall and per stage.
 * With --per-proc > 1 a segment that killed its batch worker but builds when re-run alone carries "batch":"crashed" /
 * "timeout" and is counted in summary.batchOnly: something earlier in the same process poisoned the driver.
 * Exit: 0 every segment ok or skipped, 3 some segment error / crashed / timeout / batchOnly, 2 usage or device failure. */
#include <vulkan/vulkan.h>
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif
#include "nvn_vk_sg_inline.h"
#include "nvn_vk_subgroup_stage.h"
#include "pipeprobe_spv.h"

enum { O_OK, O_ERROR, O_CRASHED, O_TIMEOUT, O_SKIPPED, O_N };
static const char *const OUTCOME[O_N] = {"ok", "error", "crashed", "timeout", "skipped"};
enum { S_VS, S_TCS, S_TES, S_GS, S_FS, S_CS, S_UNKNOWN, S_N };
static const char *const STAGE[S_N] = {"vs", "tcs", "tes", "gs", "fs", "cs", "?"};

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\') fprintf(f, "\\%c", *p);
        else if (*p < 0x20) fprintf(f, "\\u%04x", *p);
        else fputc(*p, f);
    }
    fputc('"', f);
}

/* ------------------------------------------------------------------ device (child only) */

struct dev {
    VkInstance inst;
    VkPhysicalDevice pd;
    VkDevice d;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceFeatures feat;
    uint32_t sg_stages;
    int draw_params, desc_indexing, xfb, bda, f16i8, s16, exec_stats;
    const char *ext[8];
    uint32_t next;
};

static int has_ext(const VkExtensionProperties *e, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; i++) if (!strcmp(e[i].extensionName, name)) return 1;
    return 0;
}

/* Enable every core feature the device reports (minus sparse residency, which needs sparse queues and no shader
 * uses here) plus the shader-facing extension features the offline libraries can declare. The product's device
 * (android/native/direct/vk_device.c) enables a subset; a segment the product could not consume shows up here as
 * ok while failing there, never the other way round. */
static const char *dev_open(struct dev *v, char *why, size_t wn) {
    memset(v, 0, sizeof *v);
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "pipeprobe",
                             .apiVersion = VK_API_VERSION_1_1};
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    VkResult r = vkCreateInstance(&ici, NULL, &v->inst);
    if (r != VK_SUCCESS) { snprintf(why, wn, "vkCreateInstance=%d", (int)r); return why; }
    uint32_t n = 1;
    r = vkEnumeratePhysicalDevices(v->inst, &n, &v->pd);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !n) { snprintf(why, wn, "no physical device (%d)", (int)r); return why; }
    vkGetPhysicalDeviceProperties(v->pd, &v->props);
    VkPhysicalDeviceSubgroupProperties sg = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sg};
    vkGetPhysicalDeviceProperties2(v->pd, &p2);
    v->sg_stages = v->props.apiVersion >= VK_API_VERSION_1_1 ? sg.supportedStages : 0;

    uint32_t ne = 0;
    vkEnumerateDeviceExtensionProperties(v->pd, NULL, &ne, NULL);
    VkExtensionProperties *ep = calloc(ne ? ne : 1, sizeof *ep);
    if (!ep) { snprintf(why, wn, "out of memory"); return why; }
    vkEnumerateDeviceExtensionProperties(v->pd, NULL, &ne, ep);

    VkPhysicalDeviceShaderDrawParametersFeatures dp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES};
    VkPhysicalDevice16BitStorageFeatures s16 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
    VkPhysicalDeviceDescriptorIndexingFeaturesEXT di = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
    VkPhysicalDeviceTransformFeedbackFeaturesEXT xfb = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT};
    VkPhysicalDeviceBufferDeviceAddressFeaturesKHR bda = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_KHR};
    VkPhysicalDeviceShaderFloat16Int8FeaturesKHR f16 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR};
    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pex = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR};
    void *chain = NULL;
    dp.pNext = chain; chain = &dp;
    s16.pNext = chain; chain = &s16;
#define OPT_EXT(name, st)                                         \
    if (has_ext(ep, ne, name)) { v->ext[v->next++] = name; st.pNext = chain; chain = &st; }
    OPT_EXT(VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME, di)
    OPT_EXT(VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME, xfb)
    OPT_EXT(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, bda)
    OPT_EXT(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME, f16)
    OPT_EXT(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME, pex)   // driver statistics of each built pipeline (instructions, registers ...)
#undef OPT_EXT
    free(ep);
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = chain};
    vkGetPhysicalDeviceFeatures2(v->pd, &f2);
    v->feat = f2.features;
    v->feat.sparseBinding = v->feat.sparseResidencyBuffer = v->feat.sparseResidencyImage2D = VK_FALSE;
    v->feat.sparseResidencyImage3D = v->feat.sparseResidency2Samples = v->feat.sparseResidency4Samples = VK_FALSE;
    v->feat.sparseResidency8Samples = v->feat.sparseResidency16Samples = v->feat.sparseResidencyAliased = VK_FALSE;
    f2.features = v->feat;
    bda.bufferDeviceAddressMultiDevice = VK_FALSE;   // single device; capture/replay stays as reported
    v->draw_params = dp.shaderDrawParameters;
    v->s16 = s16.storageInputOutput16;
    for (uint32_t i = 0; i < v->next; i++) {
        if (!strcmp(v->ext[i], VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME)) v->desc_indexing = di.runtimeDescriptorArray;
        if (!strcmp(v->ext[i], VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME)) v->xfb = xfb.transformFeedback;
        if (!strcmp(v->ext[i], VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) v->bda = bda.bufferDeviceAddress;
        if (!strcmp(v->ext[i], VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) v->f16i8 = f16.shaderFloat16 | f16.shaderInt8 << 1;
        if (!strcmp(v->ext[i], VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME)) v->exec_stats = pex.pipelineExecutableInfo;
    }

    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(v->pd, &nq, NULL);
    VkQueueFamilyProperties qf[16];
    if (nq > 16) nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(v->pd, &nq, qf);
    uint32_t fam = UINT32_MAX;
    for (uint32_t i = 0; i < nq && fam == UINT32_MAX; i++)
        if ((qf[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) == (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) fam = i;
    if (fam == UINT32_MAX) { snprintf(why, wn, "no graphics+compute queue family"); return why; }
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = fam,
                                   .queueCount = 1, .pQueuePriorities = &prio};
    VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f2, .queueCreateInfoCount = 1,
                              .pQueueCreateInfos = &qci, .enabledExtensionCount = v->next, .ppEnabledExtensionNames = v->ext};
    r = vkCreateDevice(v->pd, &dci, NULL, &v->d);
    if (r != VK_SUCCESS) { snprintf(why, wn, "vkCreateDevice=%d", (int)r); return why; }
    return NULL;
}

static void dev_line(FILE *f, const struct dev *v, uint32_t mask, int lower) {
    char build[92] = "unknown";   // PROP_VALUE_MAX
#ifdef __ANDROID__
    __system_property_get("ro.build.fingerprint", build);
#endif
    const VkPhysicalDeviceFeatures *x = &v->feat;
    fprintf(f, "{\"device\":");
    json_str(f, v->props.deviceName);
    fprintf(f, ",\"vendorID\":%u,\"deviceID\":%u,\"driverVersion\":%u,\"apiVersion\":%u,\"build\":",
            v->props.vendorID, v->props.deviceID, v->props.driverVersion, v->props.apiVersion);
    json_str(f, build);
    fprintf(f, ",\"supportedStages\":%u,\"lowerMask\":", v->sg_stages);
    if (lower) fprintf(f, "%u", mask); else fprintf(f, "null");
    fprintf(f, ",\"features\":{\"shaderInt64\":%u,\"shaderFloat64\":%u,\"shaderInt16\":%u,"
               "\"fragmentStoresAndAtomics\":%u,\"vertexPipelineStoresAndAtomics\":%u,"
               "\"shaderStorageImageReadWithoutFormat\":%u,\"shaderStorageImageWriteWithoutFormat\":%u,"
               "\"shaderStorageImageExtendedFormats\":%u,\"shaderImageGatherExtended\":%u,\"geometryShader\":%u,"
               "\"tessellationShader\":%u,\"shaderClipDistance\":%u,\"shaderCullDistance\":%u,\"sampleRateShading\":%u,"
               "\"dualSrcBlend\":%u,\"shaderDrawParameters\":%d,\"storageInputOutput16\":%d,\"runtimeDescriptorArray\":%d,"
               "\"transformFeedback\":%d,\"bufferDeviceAddress\":%d,\"float16Int8\":%d},\"extensions\":[",
            x->shaderInt64, x->shaderFloat64, x->shaderInt16, x->fragmentStoresAndAtomics, x->vertexPipelineStoresAndAtomics,
            x->shaderStorageImageReadWithoutFormat, x->shaderStorageImageWriteWithoutFormat,
            x->shaderStorageImageExtendedFormats, x->shaderImageGatherExtended, x->geometryShader, x->tessellationShader,
            x->shaderClipDistance, x->shaderCullDistance, x->sampleRateShading, x->dualSrcBlend, v->draw_params, v->s16,
            v->desc_indexing, v->xfb, v->bda, v->f16i8);
    for (uint32_t i = 0; i < v->next; i++) { if (i) fputc(',', f); json_str(f, v->ext[i]); }
    fprintf(f, "]}\n");
}

/* ------------------------------------------------------------------ one segment (child only) */

struct seg_result {
    int outcome, stage, lower_status, inline_status;
    uint32_t lowered, inlined;
    int has_vk; VkResult vk;
    double ms;
    char detail[256];
    char stats[2048];   // JSON object of the driver's pipeline executable statistics, empty = not captured
};

/* The driver's own statistics of a built pipeline (VK_KHR_pipeline_executable_properties): what it really compiled, after
 * its inlining and dead-code removal, so a variant whose time drops because the driver folded the work away shows it. */
static void exec_stats(const struct dev *v, VkPipeline pipe, char *out, size_t on) {
    out[0] = 0;
    if (!v->exec_stats) return;
    PFN_vkGetPipelineExecutablePropertiesKHR props = (PFN_vkGetPipelineExecutablePropertiesKHR)vkGetDeviceProcAddr(v->d, "vkGetPipelineExecutablePropertiesKHR");
    PFN_vkGetPipelineExecutableStatisticsKHR stats = (PFN_vkGetPipelineExecutableStatisticsKHR)vkGetDeviceProcAddr(v->d, "vkGetPipelineExecutableStatisticsKHR");
    if (!props || !stats) return;
    VkPipelineInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR, .pipeline = pipe};
    uint32_t ne = 0;
    if (props(v->d, &pi, &ne, NULL) != VK_SUCCESS || !ne) return;
    if (ne > 8) ne = 8;
    VkPipelineExecutablePropertiesKHR ep[8];
    for (uint32_t i = 0; i < ne; i++) ep[i] = (VkPipelineExecutablePropertiesKHR){.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR};
    if (props(v->d, &pi, &ne, ep) != VK_SUCCESS) return;
    size_t k = (size_t)snprintf(out, on, "{");
    for (uint32_t e = 0; e < ne && k < on; e++) {
        VkPipelineExecutableInfoKHR ei = {.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR, .pipeline = pipe, .executableIndex = e};
        uint32_t ns = 0;
        if (stats(v->d, &ei, &ns, NULL) != VK_SUCCESS) continue;
        if (ns > 64) ns = 64;
        VkPipelineExecutableStatisticKHR st[64];
        for (uint32_t i = 0; i < ns; i++) st[i] = (VkPipelineExecutableStatisticKHR){.sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR};
        if (stats(v->d, &ei, &ns, st) != VK_SUCCESS) continue;
        for (uint32_t i = 0; i < ns && k < on; i++) {
            char name[VK_MAX_DESCRIPTION_SIZE + 8];
            size_t j = 0;
            for (const char *c = st[i].name; *c && j + 2 < sizeof name; c++) if (*c != '"' && *c != '\\' && (unsigned char)*c >= 0x20) name[j++] = *c;
            name[j] = 0;
            k += (size_t)snprintf(out + k, on - k, "%s\"%u:%s\":", k > 1 ? "," : "", e, name);
            if (k >= on) break;
            switch (st[i].format) {
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR: k += (size_t)snprintf(out + k, on - k, "%u", st[i].value.b32); break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR: k += (size_t)snprintf(out + k, on - k, "%lld", (long long)st[i].value.i64); break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR: k += (size_t)snprintf(out + k, on - k, "%llu", (unsigned long long)st[i].value.u64); break;
            default: k += (size_t)snprintf(out + k, on - k, "%g", st[i].value.f64); break;
            }
        }
    }
    if (k + 2 < on) { out[k] = '}'; out[k + 1] = 0; } else out[0] = 0;   // truncated: drop rather than write broken JSON
}

static uint32_t *read_file_words(const char *path, uint32_t *nw) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint32_t *w = n >= 20 && n % 4 == 0 ? malloc((size_t)n) : NULL;
    if (w && fread(w, 1, (size_t)n, f) != (size_t)n) { free(w); w = NULL; }
    fclose(f);
    *nw = (uint32_t)(n / 4);
    return w;
}

static VkFormat loc_format(const struct pp_loc *l, int vertex) {
    if (l->kind == PP_K_FLOAT) return vertex ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R16G16B16A16_SFLOAT;
    return l->kind == PP_K_SINT ? VK_FORMAT_R32G32B32A32_SINT : VK_FORMAT_R32G32B32A32_UINT;
}

/* Phase marks for the parent: where a crashing child was. */
static FILE *g_ctl;
static void mark(const char *what, uint32_t idx, int a, int b) {
    fprintf(g_ctl, "%s %u %d %d\n", what, idx, a, b);
    fflush(g_ctl);
}

#define VKCHK(call, name)                                                              \
    do {                                                                               \
        VkResult r_ = (call);                                                          \
        if (r_ != VK_SUCCESS) {                                                        \
            res->outcome = O_ERROR; res->has_vk = 1; res->vk = r_;                     \
            snprintf(res->detail, sizeof res->detail, "%s", name);                     \
            goto out;                                                                  \
        }                                                                              \
    } while (0)

static void run_segment(const struct dev *v, const char *path, uint32_t idx, int lower, uint32_t mask, struct seg_result *res) {
    memset(res, 0, sizeof *res);
    res->stage = S_UNKNOWN;
    struct pp_mod m;
    memset(&m, 0, sizeof m);
    uint32_t nw = 0, *orig = read_file_words(path, &nw), *low = NULL, *inl = NULL, *vs = NULL;
    VkShaderModule mod = VK_NULL_HANDLE, vmod = VK_NULL_HANDLE;
    VkDescriptorSetLayout dsl[32] = {0};
    uint32_t nset = 0;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkRenderPass rp = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    char why[256] = "";
    if (!orig || orig[0] != 0x07230203u) {
        res->outcome = O_ERROR;
        snprintf(res->detail, sizeof res->detail, "not a SPIR-V file");
        goto out;
    }
    {   // execution model of the module as stored
        struct pp_mod m0;
        const char *e = pp_parse(&m0, orig, nw);
        res->stage = e ? S_UNKNOWN : m0.model <= 5 ? (int)m0.model : S_UNKNOWN;
        pp_free(&m0);
        if (e) { res->outcome = O_SKIPPED; snprintf(res->detail, sizeof res->detail, "parse: %s", e); goto out; }
    }
    mark("S", idx, res->stage, 0);
    const uint32_t *code = orig;
    uint32_t code_nw = nw;
    if (lower) {   // the product's order (backend_vulkan.c): subgroup helpers inlined first, then the subgroup-stage lowering
        uint32_t inw = 0, sites = 0;
        int ist = 0;
        inl = nvn_vk_sg_inline(orig, nw, &inw, &sites, &ist);
        res->inline_status = ist;
        if (ist == NVK_SGI_INLINED && inl) { code = inl; code_nw = inw; res->inlined = sites; }
        uint32_t onw = 0, cnt = 0;
        int st = 0;
        low = nvn_vk_subgroup_stage(code, code_nw, mask, &onw, &cnt, &st);
        res->lower_status = st;
        if (st == NVK_SG_REWRITTEN && low) { code = low; code_nw = onw; res->lowered = cnt; }
    }
    mark("L", idx, (int)res->lowered, res->lower_status);
    if (res->stage == S_TCS || res->stage == S_TES || res->stage == S_GS || res->stage == S_UNKNOWN) {
        res->outcome = O_SKIPPED;
        snprintf(res->detail, sizeof res->detail, "stage not probed");
        goto out;
    }
    const char *e = pp_parse(&m, code, code_nw);
    struct pp_desc d[256];
    uint32_t nd = 0, push = 0, nloc = 0;
    struct pp_loc loc[PP_MAX_LOC];
    if (!e) e = pp_descriptors(&m, d, 256, &nd, why, sizeof why);
    if (!e && (push = pp_push_bytes(&m)) == PP_NONE) e = "push-constant size not computable";
    if (!e && res->stage == S_VS) e = pp_locations(&m, 1, loc, &nloc, why, sizeof why);
    if (!e && res->stage == S_FS) e = pp_locations(&m, 3, loc, &nloc, why, sizeof why);
    uint32_t vs_nw = 0;
    if (!e && res->stage == S_FS) e = pp_emit_vs(&m, &vs, &vs_nw, why, sizeof why);
    const VkPhysicalDeviceLimits *lim = &v->props.limits;
    for (uint32_t i = 0; !e && i < nd; i++) {
        if (d[i].type == PP_D_INPUT_ATTACHMENT) e = "input attachment (needs a subpass input; not probed)";
        else if (d[i].set >= 32 || d[i].set >= lim->maxBoundDescriptorSets) { snprintf(why, sizeof why, "descriptor set %u beyond maxBoundDescriptorSets %u", d[i].set, lim->maxBoundDescriptorSets); e = why; }
        else if (d[i].set + 1 > nset) nset = d[i].set + 1;
    }
    if (!e && push > lim->maxPushConstantsSize) { snprintf(why, sizeof why, "push constants %u > limit %u", push, lim->maxPushConstantsSize); e = why; }
    if (!e && nloc > lim->maxVertexInputAttributes && res->stage == S_VS) { snprintf(why, sizeof why, "%u vertex input locations > limit %u", nloc, lim->maxVertexInputAttributes); e = why; }
    if (!e && nloc > lim->maxColorAttachments && res->stage == S_FS) { snprintf(why, sizeof why, "%u colour locations > limit %u", nloc, lim->maxColorAttachments); e = why; }
    if (e) { res->outcome = O_SKIPPED; snprintf(res->detail, sizeof res->detail, "reflect: %s", e); goto out; }

    VkShaderStageFlags sbit = res->stage == S_CS ? VK_SHADER_STAGE_COMPUTE_BIT : res->stage == S_VS ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    VkShaderModuleCreateInfo smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = (size_t)code_nw * 4, .pCode = code};
    mark("C", idx, 0, 0);   // from here on the driver runs
    VKCHK(vkCreateShaderModule(v->d, &smi, NULL, &mod), "vkCreateShaderModule");
    if (vs) {
        VkShaderModuleCreateInfo vmi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = (size_t)vs_nw * 4, .pCode = vs};
        VKCHK(vkCreateShaderModule(v->d, &vmi, NULL, &vmod), "vkCreateShaderModule(paired vertex)");
    }
    for (uint32_t s = 0; s < nset; s++) {
        VkDescriptorSetLayoutBinding b[256];
        uint32_t nb = 0;
        for (uint32_t i = 0; i < nd; i++) {
            if (d[i].set != s) continue;
            b[nb++] = (VkDescriptorSetLayoutBinding){.binding = d[i].binding, .descriptorType = (VkDescriptorType)d[i].type,
                                                     .descriptorCount = d[i].count ? d[i].count : 1, .stageFlags = sbit};
        }
        VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = nb, .pBindings = b};
        VKCHK(vkCreateDescriptorSetLayout(v->d, &li, NULL, &dsl[s]), "vkCreateDescriptorSetLayout");
    }
    VkPushConstantRange pr = {.stageFlags = sbit, .offset = 0, .size = push};
    VkPipelineLayoutCreateInfo pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = nset,
                                      .pSetLayouts = dsl, .pushConstantRangeCount = push ? 1 : 0, .pPushConstantRanges = &pr};
    VKCHK(vkCreatePipelineLayout(v->d, &pli, NULL, &layout), "vkCreatePipelineLayout");
    const char *entry = (const char *)(m.w + m.entry + 3);

    if (res->stage == S_CS) {
        VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                          .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                    .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = mod, .pName = entry},
                                          .layout = layout,
                                          .flags = v->exec_stats ? VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR : 0};
        double t0 = now_ms();
        VkResult r = vkCreateComputePipelines(v->d, VK_NULL_HANDLE, 1, &ci, NULL, &pipe);
        res->ms = now_ms() - t0;
        VKCHK(r, "vkCreateComputePipelines");
        res->outcome = O_OK;
        exec_stats(v, pipe, res->stats, sizeof res->stats);
        goto out;
    }

    /* graphics: render pass (no attachments for the vertex-only pipeline) */
    VkAttachmentDescription att[PP_MAX_LOC];
    VkAttachmentReference ref[PP_MAX_LOC];
    VkPipelineColorBlendAttachmentState cba[PP_MAX_LOC];
    uint32_t natt = 0, ncol = res->stage == S_FS ? nloc : 0;
    for (uint32_t i = 0; i < ncol; i++) {
        cba[i] = (VkPipelineColorBlendAttachmentState){.colorWriteMask = 0xF};
        if (!loc[i].used) { ref[i] = (VkAttachmentReference){VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED}; continue; }
        att[natt] = (VkAttachmentDescription){.format = loc_format(&loc[i], 0), .samples = VK_SAMPLE_COUNT_1_BIT,
                                              .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                              .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                              .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                              .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                              .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        ref[i] = (VkAttachmentReference){natt++, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }
    VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = ncol, .pColorAttachments = ref};
    VkRenderPassCreateInfo rpi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = natt, .pAttachments = att,
                                  .subpassCount = 1, .pSubpasses = &sub};
    VKCHK(vkCreateRenderPass(v->d, &rpi, NULL, &rp), "vkCreateRenderPass");

    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = vs ? vmod : mod, .pName = vs ? "main" : entry},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = mod, .pName = entry}};
    VkVertexInputAttributeDescription va[PP_MAX_LOC];
    uint32_t nva = 0;
    for (uint32_t i = 0; res->stage == S_VS && i < nloc; i++)
        if (loc[i].used) va[nva++] = (VkVertexInputAttributeDescription){.location = i, .binding = 0, .format = loc_format(&loc[i], 1), .offset = 16 * i};
    VkVertexInputBindingDescription vb = {.binding = 0, .stride = 16 * (nloc ? nloc : 1), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                               .vertexBindingDescriptionCount = nva ? 1 : 0, .pVertexBindingDescriptions = &vb,
                                               .vertexAttributeDescriptionCount = nva, .pVertexAttributeDescriptions = va};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .rasterizerDiscardEnable = res->stage == S_VS, .polygonMode = VK_POLYGON_MODE_FILL,
                                                 .cullMode = VK_CULL_MODE_NONE, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = ncol, .pAttachments = cba};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyn};
    int frag = res->stage == S_FS;
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = frag ? 2 : 1, .pStages = st,
                                       .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                       .pViewportState = frag ? &vp : NULL, .pRasterizationState = &rs,
                                       .pMultisampleState = frag ? &ms : NULL, .pColorBlendState = frag ? &cb : NULL,
                                       .pDynamicState = frag ? &ds : NULL, .layout = layout, .renderPass = rp, .subpass = 0};
    double t0 = now_ms();
    VkResult r = vkCreateGraphicsPipelines(v->d, VK_NULL_HANDLE, 1, &gi, NULL, &pipe);
    res->ms = now_ms() - t0;
    VKCHK(r, "vkCreateGraphicsPipelines");
    res->outcome = O_OK;
out:
    if (res->outcome == O_ERROR && res->has_vk && res->vk == VK_ERROR_DEVICE_LOST)
        return;   // device gone: leave the handles, the worker exits after reporting
    if (pipe) vkDestroyPipeline(v->d, pipe, NULL);
    if (rp) vkDestroyRenderPass(v->d, rp, NULL);
    if (layout) vkDestroyPipelineLayout(v->d, layout, NULL);
    for (uint32_t s = 0; s < nset; s++) if (dsl[s]) vkDestroyDescriptorSetLayout(v->d, dsl[s], NULL);
    if (vmod) vkDestroyShaderModule(v->d, vmod, NULL);
    if (mod) vkDestroyShaderModule(v->d, mod, NULL);
    pp_free(&m);
    free(vs);
    free(low);
    free(inl);
    free(orig);
}

static void seg_json(FILE *f, const char *key, const struct seg_result *r, int signal, int retried) {
    fprintf(f, "{\"key\":");
    json_str(f, key);
    fprintf(f, ",\"stage\":\"%s\",\"inlined\":%u,\"inlineStatus\":%d,\"lowered\":%u,\"lowerStatus\":%d,\"outcome\":\"%s\",\"vkResult\":",
            STAGE[r->stage], r->inlined, r->inline_status, r->lowered, r->lower_status, OUTCOME[r->outcome]);
    if (r->has_vk) fprintf(f, "%d", (int)r->vk); else fprintf(f, "null");
    fprintf(f, ",\"signal\":");
    if (signal) fprintf(f, "%d", signal); else fprintf(f, "null");
    fprintf(f, ",\"ms\":%.2f,\"detail\":", r->ms);
    json_str(f, r->detail);
    if (retried) fprintf(f, ",\"batch\":\"%s\"", retried == 1 ? "crashed" : "timeout");
    if (r->stats[0]) fprintf(f, ",\"stats\":%s", r->stats);
    fprintf(f, "}\n");
}

/* Worker: own device, segments [from, to); control lines to fd. */
static void worker(char **paths, char **keys, uint32_t from, uint32_t to, int lower, int device_mask, uint32_t mask,
                   int want_device_line, int fd) {
    g_ctl = fdopen(fd, "w");
    if (!g_ctl) _exit(2);
    struct dev v;
    char why[256];
    if (dev_open(&v, why, sizeof why)) {
        fprintf(g_ctl, "F ");
        json_str(g_ctl, why);
        fprintf(g_ctl, "\n");
        fflush(g_ctl);
        _exit(2);
    }
    if (device_mask) mask = v.sg_stages;
    if (want_device_line) { fprintf(g_ctl, "D "); dev_line(g_ctl, &v, mask, lower); fflush(g_ctl); }
    for (uint32_t i = from; i < to; i++) {
        mark("B", i, 0, 0);
        struct seg_result r;
        run_segment(&v, paths[i], i, lower, mask, &r);
        fprintf(g_ctl, "J %u %d %d ", i, r.stage, r.outcome);
        seg_json(g_ctl, keys[i], &r, 0, 0);
        fflush(g_ctl);
        if (r.has_vk && r.vk == VK_ERROR_DEVICE_LOST) break;
    }
    fflush(g_ctl);
    _exit(0);   // no destructors: vendor driver threads may still hold locks (see capprobe.c)
}

/* ------------------------------------------------------------------ parent */

static int g_count[S_N][O_N];
static int g_batch_only;   // died / hung inside a batch, finished when re-run alone: driver state carried across pipelines

struct run_state {
    uint32_t next;            // first segment the worker has not finished
    int cur_stage, cur_lowered, cur_lstatus, phase;   // phase: 0 none, 'B' read, 'S' lower, 'L' reflect, 'C' driver
    double seg_t0;
    int fatal;
    int began;                      // the worker started at least one segment (else it died creating its device)
    int last_stage, last_outcome;   // the last finished segment, as the child reported it
    char last_json[1024];
};

static const char *phase_name(int p) {
    switch (p) {
    case 'B': return "reading the module";
    case 'S': return "subgroup-stage lowering";
    case 'L': return "layout reflection";
    case 'C': return "the driver (shader module / layout / pipeline creation)";
    default: return "device creation";
    }
}

/* Runs a worker for [from, to); prints its result lines; returns the index of the segment it died on, or `to`
 * when it finished (or stopped after a device loss at next). *how: 1 crashed, 2 timeout, 0 clean. *sig: signal. */
static uint32_t run_worker(char **paths, char **keys, uint32_t from, uint32_t to, int lower, int device_mask, uint32_t mask,
                           int want_device_line, unsigned timeout_s, int *how, int *sig, struct run_state *s, int echo) {
    int fds[2];
    *how = 0; *sig = 0;
    if (pipe(fds)) { perror("pipe"); s->fatal = 1; return from; }
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); s->fatal = 1; return from; }
    if (pid == 0) {
        close(fds[0]);
        worker(paths, keys, from, to, lower, device_mask, mask, want_device_line, fds[1]);
    }
    close(fds[1]);
    s->next = from; s->phase = 0; s->began = 0; s->cur_stage = S_UNKNOWN; s->cur_lowered = 0; s->cur_lstatus = 0;
    s->seg_t0 = now_ms();
    char buf[8192];
    size_t have = 0;
    int eof = 0, killed = 0;
    while (!eof) {
        double left = timeout_s * 1000.0 - (now_ms() - s->seg_t0);
        if (left <= 0) { kill(pid, SIGKILL); killed = 1; break; }
        struct pollfd pf = {.fd = fds[0], .events = POLLIN};
        int pr = poll(&pf, 1, (int)(left < 1000 ? left + 1 : 1000));
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) continue;
        ssize_t n = read(fds[0], buf + have, sizeof buf - 1 - have);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { eof = 1; n = 0; }
        have += (size_t)n;
        buf[have] = 0;
        char *line = buf, *nl;
        while ((nl = strchr(line, '\n'))) {
            *nl = 0;
            unsigned idx = 0;
            int a = 0, b = 0;
            if (line[0] == 'D' && line[1] == ' ') { puts(line + 2); fflush(stdout); }
            else if (line[0] == 'F' && line[1] == ' ') {
                printf("{\"device\":null,\"error\":%s}\n", line + 2);
                fflush(stdout);
                s->fatal = 1;
            } else if (sscanf(line, "J %u %d %d", &idx, &a, &b) == 3) {
                char *json = strchr(line, '{');
                if (json && echo) { puts(json); fflush(stdout); }
                if (echo && a >= 0 && a < S_N && b >= 0 && b < O_N) g_count[a][b]++;
                s->next = idx + 1; s->phase = 0;
                s->last_stage = a; s->last_outcome = b;
                if (json) snprintf(s->last_json, sizeof s->last_json, "%s", json);
            } else if (sscanf(line, "%*c %u %d %d", &idx, &a, &b) == 3) {
                if (line[0] == 'B') { s->began = 1; s->seg_t0 = now_ms(); s->cur_stage = S_UNKNOWN; s->cur_lowered = 0; s->cur_lstatus = 0; }
                if (line[0] == 'S') s->cur_stage = a;
                if (line[0] == 'L') { s->cur_lowered = a; s->cur_lstatus = b; }
                s->phase = line[0];
            }
            line = nl + 1;
        }
        have = strlen(line);
        memmove(buf, line, have);
        if (have == sizeof buf - 1) have = 0;   // overlong garbage line: drop
    }
    close(fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (s->fatal) return from;
    if (s->next >= to) return to;
    if (killed) { *how = 2; *sig = SIGKILL; return s->next; }
    if (WIFSIGNALED(status)) { *how = 1; *sig = WTERMSIG(status); return s->next; }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return s->next;   // stopped after a device loss: resume there
    *how = 1;   // exited non-zero in the middle of a segment (driver called exit?)
    return s->next;
}

static void report_dead(const char *key, const struct run_state *s, int how, int sig, int retried_from) {
    struct seg_result r;
    memset(&r, 0, sizeof r);
    r.stage = s->cur_stage; r.lowered = (uint32_t)s->cur_lowered; r.lower_status = s->cur_lstatus;
    r.outcome = how == 2 ? O_TIMEOUT : O_CRASHED;
    r.ms = now_ms() - s->seg_t0;
    snprintf(r.detail, sizeof r.detail, "%s in %s", how == 2 ? "killed after the timeout" : sig ? "child died" : "child exited mid-segment",
             phase_name(s->phase));
    seg_json(stdout, key, &r, sig, retried_from);
    fflush(stdout);
    g_count[r.stage][r.outcome]++;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void usage(void) {
    fprintf(stderr, "usage: pipeprobe [--lower device|<mask> | --no-lower] [--timeout <s>] [--per-proc <n>] <dir>\n");
}

int main(int argc, char **argv) {
    int lower = 1, device_mask = 1;
    uint32_t mask = 0, per_proc = 1;
    unsigned timeout_s = 30;
    const char *dir = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--lower") && i + 1 < argc) {
            i++;
            if (!strcmp(argv[i], "device")) { lower = 1; device_mask = 1; }
            else { char *end; mask = (uint32_t)strtoul(argv[i], &end, 0); if (*end) { usage(); return 2; } lower = 1; device_mask = 0; }
        } else if (!strcmp(argv[i], "--no-lower")) { lower = 0; device_mask = 0; }
        else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) timeout_s = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--per-proc") && i + 1 < argc) per_proc = (uint32_t)atoi(argv[++i]);
        else if (argv[i][0] != '-' && !dir) dir = argv[i];
        else { usage(); return 2; }
    }
    if (!dir || !timeout_s || !per_proc) { usage(); _exit(2); }
    DIR *dp = opendir(dir);
    if (!dp) { perror(dir); _exit(2); }
    uint32_t n = 0, cap = 1024;
    char **names = malloc(cap * sizeof *names);
    struct dirent *de;
    while (names && (de = readdir(dp))) {
        size_t l = strlen(de->d_name);
        if (l < 5 || strcmp(de->d_name + l - 4, ".spv")) continue;
        if (n == cap) { char **nn = realloc(names, (cap *= 2) * sizeof *names); if (!nn) { names = NULL; break; } names = nn; }
        names[n++] = strdup(de->d_name);
    }
    closedir(dp);
    if (!names) { fprintf(stderr, "out of memory\n"); _exit(2); }
    if (!n) { fprintf(stderr, "%s: no *.spv\n", dir); _exit(2); }
    qsort(names, n, sizeof *names, cmp_str);
    char **paths = malloc(n * sizeof *paths), **keys = malloc(n * sizeof *keys);
    for (uint32_t i = 0; i < n; i++) {
        size_t l = strlen(dir) + strlen(names[i]) + 2;
        paths[i] = malloc(l);
        snprintf(paths[i], l, "%s/%s", dir, names[i]);
        keys[i] = strdup(names[i]);
        keys[i][strlen(keys[i]) - 4] = 0;
    }
    struct run_state s;
    memset(&s, 0, sizeof s);
    int want_dev = 1;
    uint32_t i = 0;
    while (i < n) {
        uint32_t to = i + per_proc < n ? i + per_proc : n;
        int how, sig;
        uint32_t at = run_worker(paths, keys, i, to, lower, device_mask, mask, want_dev, timeout_s, &how, &sig, &s, 1);
        if (s.fatal) { fprintf(stderr, "pipeprobe: device setup failed, stopping\n"); _exit(2); }
        if (how && !s.began) {   // died before its first segment: device creation itself crashed or hung
            fprintf(stdout, "{\"device\":null,\"error\":\"worker %s during device creation (signal %d)\"}\n",
                    how == 2 ? "timed out" : "crashed", sig);
            _exit(2);
        }
        want_dev = 0;
        if (!how) { i = at > i ? at : i + 1; continue; }
        if (to - i > 1) {   // batch: confirm the dying segment alone in a fresh process
            int how2, sig2;
            struct run_state s2;
            memset(&s2, 0, sizeof s2);
            uint32_t at2 = run_worker(paths, keys, at, at + 1, lower, device_mask, mask, 0, timeout_s, &how2, &sig2, &s2, 0);
            if (s2.fatal) _exit(2);
            if (how2) report_dead(keys[at], &s2, how2, sig2, how);
            else if (at2 == at + 1) {   // isolated run finished: print its line, marked with the batch verdict
                char *j = s2.last_json, *end = strrchr(j, '}');
                if (end) {
                    *end = 0;
                    printf("%s,\"batch\":\"%s\"}\n", j, how == 2 ? "timeout" : "crashed");
                    fflush(stdout);
                }
                if (s2.last_stage >= 0 && s2.last_stage < S_N && s2.last_outcome >= 0 && s2.last_outcome < O_N)
                    g_count[s2.last_stage][s2.last_outcome]++;
                g_batch_only++;
            }
        } else {
            report_dead(keys[at], &s, how, sig, 0);
        }
        i = at + 1;
    }
    int bad = 0, tot[O_N] = {0};
    printf("{\"summary\":{\"total\":%u", n);
    for (int o = 0; o < O_N; o++) {
        for (int st = 0; st < S_N; st++) tot[o] += g_count[st][o];
        printf(",\"%s\":%d", OUTCOME[o], tot[o]);
    }
    printf(",\"byStage\":{");
    int first = 1;
    for (int st = 0; st < S_N; st++) {
        int any = 0;
        for (int o = 0; o < O_N; o++) any += g_count[st][o];
        if (!any) continue;
        printf("%s\"%s\":{", first ? "" : ",", STAGE[st]);
        first = 0;
        for (int o = 0; o < O_N; o++) printf("%s\"%s\":%d", o ? "," : "", OUTCOME[o], g_count[st][o]);
        printf("}");
    }
    printf("},\"lower\":");
    if (!lower) printf("\"none\""); else if (device_mask) printf("\"device\""); else printf("\"0x%x\"", mask);
    printf(",\"perProc\":%u,\"timeoutS\":%u,\"batchOnly\":%d}}\n", per_proc, timeout_s, g_batch_only);
    bad = tot[O_ERROR] + tot[O_CRASHED] + tot[O_TIMEOUT] + g_batch_only;
    fflush(stdout);
    _exit(bad ? 3 : 0);
}
