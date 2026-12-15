// 单测 t_m3pso：Metal 3 管线编译（卡 M3-8 / #115；gal_be.h 表中「管线与归档」「管线特化」两行）。
// 同一台 Mac 上按后端各起子进程（nxgal_init 是单例），期望全部手算：
//   ① NXGAL_BE=mtl3：pso_desc 出 MTLRenderPipelineDescriptor，颜色 / 采样 / 拓扑 / a2c / a2one / 顶点描述符逐项与状态对应；
//      gal_pso_can_specialize() 为假；5 个只差写掩码的管线键全建成，「管线现建」正好 5 行（每条 1 行，不静默）；
//      反证：库里没有的片元函数 → 描述建不出；没有顶点函数的描述 → gal_new_render_pso 返回空且带错误（断言不是摆设）。
//   ② NXGAL_BE=mtl3 的异步口径：gal_new_render_pso_async 走老 completionHandler，取用时照记「管线现建」（1 行，带「异步」）。
//   ③ 不设 NXGAL_BE：pso_desc 出 Metal 4 描述（respondsToSelector 区分），特化计数增加 —— Metal 4 主路径没被改坏。
#import "../gal_internal.h"
#import <QuartzCore/CAMetalLayer.h>
#import "../gal_draw_internal.h"
#include "../gal_formats.h"
#include "fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <mach-o/dyld.h>
#include <objc/runtime.h>

GAL_MTL4_ZONE_BEGIN   // Metal 4 可用性区（gal_internal.h）：程序里的函数描述是 Metal 4 形态

// gal_state.m 单测钩子：按当前 GAL 状态 + 程序出管线描述（不建管线）
id nxgal_test_pso_desc(const gal_prog *pg, int32_t unspec);

static int g_fail, g_checks;
#define CHECK(cond, ...) do { g_checks++; if (!(cond)) { g_fail++; printf("  ✗ " __VA_ARGS__); printf("\n"); } } while (0)

// 顶点 / 片元：顶点读两个 stage_in 属性（属性 0/1 → 缓冲槽 GAL_VB_BASE），片元原样输出
static const char *k_msl =
"#include <metal_stdlib>\nusing namespace metal;\n"
"struct VIn { float2 pos [[attribute(0)]]; float2 uv [[attribute(1)]]; };\n"
"struct VOut { float4 pos [[position]]; float2 uv; };\n"
"vertex VOut vs_main(VIn in [[stage_in]]) { VOut o; o.pos = float4(in.pos, 0.0, 1.0); o.uv = in.uv; return o; }\n"
"fragment float4 fs_main(VOut in [[stage_in]]) { return float4(in.uv, 0.0, 1.0); }\n"
"struct Tint { constant float4 *rgba [[id(0)]]; };\n"
"vertex VOut vs_sample(VIn in [[stage_in]], constant Tint &t [[buffer(0)]]) { VOut o; o.pos = float4(in.pos, 0.0, t.rgba[0].w); o.uv = in.uv + float2(0.5 * t.rgba[0].y, 0); return o; }\n"
"struct Sampled { texture2d<float> tex [[id(0)]]; sampler smp [[id(1)]]; };\n"
"fragment float4 fs_sample(VOut in [[stage_in]], constant Tint &t [[buffer(0)]], constant Sampled &s [[buffer(2)]]) { return t.rgba[0] * s.tex.sample(s.smp, in.uv); }\n"
"struct Pairs { array<texture2d<float>,2> tex [[id(0)]]; array<sampler,2> smp [[id(2)]]; };\n"
"fragment float4 fs_pairs(VOut in [[stage_in]], constant Pairs &a [[buffer(2)]], constant Pairs &b [[buffer(4)]]) {\n"
"    return float4(a.tex[0].sample(a.smp[0], in.uv).r, a.tex[1].sample(a.smp[1], in.uv).r,\n"
"                  b.tex[1].sample(b.smp[1], in.uv).r, b.tex[0].sample(b.smp[0], in.uv).r); }\n"
"struct Storage { const device uint *values [[id(0)]]; constant uint *sizes [[id(1)]]; };\n"
"vertex VOut vs_storage(VIn in [[stage_in]], constant Storage &s [[buffer(1)]], constant uint *lens [[buffer(24)]]) {\n"
"    VOut o; o.pos = float4(in.pos,0,1); o.uv = float2(s.values[0], s.sizes[0] == lens[0] ? s.sizes[0] : 255u) + in.uv; return o; }\n"
"fragment float4 fs_storage(VOut in [[stage_in]], constant Storage &s [[buffer(1)]], constant uint *lens [[buffer(24)]]) {\n"
"    float n = s.sizes[0] == lens[0] ? s.sizes[0] : 255u; return float4(in.uv.x, s.values[0], in.uv.y + 2*n, 255) / 255.0; }\n"
"struct CArgs { const device uint *input [[id(0)]]; device uint *output [[id(1)]]; constant uint *bias [[id(2)]]; texture2d<float> tex [[id(3)]]; sampler smp [[id(4)]]; const device uint *sizes [[id(5)]]; texture2d<float, access::write> image [[id(6)]]; texture_buffer<uint> btex [[id(7)]]; texture_buffer<uint, access::write> bimg [[id(8)]]; };\n"
"kernel void cs_args(constant CArgs &a [[buffer(0)]], constant uint *lens [[buffer(24)]], uint gid [[thread_position_in_grid]]) { float4 c = a.tex.sample(a.smp,float2(0.5)); a.output[gid] = a.input[gid] + a.bias[0] + (a.sizes[0] == lens[0] ? uint(c.r * 255.0) : 1000u) + a.btex.read(gid).x; a.image.write(float4(0,0,1,1),uint2(gid % 8,gid / 8)); a.bimg.write(90u,gid); }\n"
"struct CLengths { device uint *output [[id(0)]]; constant uint *lengths [[id(1)]]; constant uint *bias [[id(2)]]; };\n"
"kernel void cs_lengths(constant CLengths &a [[buffer(0)]], uint gid [[thread_position_in_grid]]) { if (gid == 0) { a.output[0] = a.lengths[4]; a.output[1] = a.lengths[5]; a.output[2] = a.lengths[11]; a.output[3] = a.bias[0]; } }\n"
"kernel void cs_main(device uint *o [[buffer(0)]], uint gid [[thread_position_in_grid]]) { o[gid] = gid; }\n";

// 造一条「程序」：函数描述（库 + 名）+ 两个顶点输入属性 + 一张 RGBA8 渲染目标；成功返回 1
static int pso_fixture(gal_prog *pg, uint32_t *rt) {
    memset((void *)pg, 0, sizeof *pg);
    NSError *e = nil;
    id<MTLLibrary> lib = fx_lib(g_gdev, @"m3pso", @(k_msl), &e);
    if (!lib) { printf("  ✗ 建着色器库失败：%s\n", e.localizedDescription.UTF8String); return 0; }
    pg->hash = 0x0000011500000001ull;
    pg->fn[1] = gal_be_fn_desc(lib, @"vs_main");
    pg->fn[5] = gal_be_fn_desc(lib, @"fs_main");
    pg->vs_inputs = 0x3;   // 属性 0、1
    pg->fs_outputs = 1;
    pg->live = 1;
    nxgal_tex_info ri = {64, 64, 1, 1, 1, 1, 1, 4, 36, 0, 1, {2, 3, 4, 5}};   // 36 = GAL RGBA8
    *rt = nxgal_tex_create(&ri);
    if (!*rt) { printf("  ✗ 建渲染目标失败\n"); return 0; }
    nxgal_set_render_targets(rt, 1, 0);
    nxgal_vattr a[2] = {{0, 0, 0, F_R32G32Float}, {0, 8, 0, F_R32G32Float}};
    nxgal_set_vertex_attribs(a, 2);
    nxgal_vbuf vb; memset(&vb, 0, sizeof vb); vb.stride = 16;
    nxgal_set_vertex_buffers(&vb, 1);
    return 1;
}

static int run_m3(void) {
    CHECK(gal_be_kind() == GAL_BE_MTL3, "后端 %d ≠ Metal 3", gal_be_kind());
    CHECK(gal_pso_can_specialize() == 0, "Metal 3 下 gal_pso_can_specialize 应为假，实得 %d", gal_pso_can_specialize());
    gal_prog pg; uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    // 状态：三角形、混合开（Add / One / Zero）、写掩码 RGB、a2c + a2one 开
    nxgal_set_topology(4);
    nxgal_blend b; memset(&b, 0, sizeof b); b.enable = 1; b.color_op = b.alpha_op = 1; b.color_src = b.alpha_src = 2; b.color_dst = b.alpha_dst = 1;
    nxgal_set_blend(0, &b);
    uint32_t mask = 0x7;
    nxgal_set_color_masks(&mask, 1);
    nxgal_set_multisample(1, 0, 1);
    id d = nxgal_test_pso_desc(&pg, 0);
    CHECK(d != nil, "Metal 3：pso_desc 返回空");
    CHECK([d isKindOfClass:[MTLRenderPipelineDescriptor class]], "Metal 3：描述类 %s 不是 MTLRenderPipelineDescriptor", d ? class_getName([d class]) : "空");
    CHECK([d respondsToSelector:@selector(vertexFunction)], "Metal 3：描述没有 vertexFunction（函数没按名取）");
    if (d) {
        MTLRenderPipelineDescriptor *r = d;
        CHECK(r.rasterizationEnabled, "Metal 3：rasterizationEnabled 应为 YES");
        CHECK(r.rasterSampleCount == 1, "Metal 3：rasterSampleCount %lu ≠ 1", (unsigned long)r.rasterSampleCount);
        CHECK(r.inputPrimitiveTopology == MTLPrimitiveTopologyClassTriangle, "Metal 3：拓扑类 %lu ≠ 三角形", (unsigned long)r.inputPrimitiveTopology);
        CHECK(r.alphaToCoverageEnabled, "Metal 3：alphaToCoverageEnabled 应为 YES");
        CHECK(r.alphaToOneEnabled, "Metal 3：alphaToOneEnabled 应为 YES");
        MTLRenderPipelineColorAttachmentDescriptor *c = r.colorAttachments[0];
        CHECK(c.pixelFormat == MTLPixelFormatRGBA8Unorm, "Metal 3：颜色 0 格式 %lu ≠ RGBA8", (unsigned long)c.pixelFormat);
        CHECK(c.writeMask == (MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue), "Metal 3：写掩码 %lx ≠ RGB", (unsigned long)c.writeMask);
        CHECK(c.blendingEnabled, "Metal 3：混合没开");
        CHECK(c.rgbBlendOperation == MTLBlendOperationAdd && c.sourceRGBBlendFactor == MTLBlendFactorOne && c.destinationRGBBlendFactor == MTLBlendFactorZero,
              "Metal 3：混合参数（Add/One/Zero）不符");
        MTLVertexDescriptor *vd = r.vertexDescriptor;
        CHECK(vd != nil, "Metal 3：顶点描述符为空");
        if (vd) {
            CHECK(vd.attributes[0].format == MTLVertexFormatFloat2 && vd.attributes[0].offset == 0 && vd.attributes[0].bufferIndex == GAL_VB_BASE,
                  "Metal 3：属性 0（格式 %lu 偏移 %lu 槽 %lu）不符", (unsigned long)vd.attributes[0].format, (unsigned long)vd.attributes[0].offset, (unsigned long)vd.attributes[0].bufferIndex);
            CHECK(vd.attributes[1].format == MTLVertexFormatFloat2 && vd.attributes[1].offset == 8 && vd.attributes[1].bufferIndex == GAL_VB_BASE,
                  "Metal 3：属性 1（格式 %lu 偏移 %lu 槽 %lu）不符", (unsigned long)vd.attributes[1].format, (unsigned long)vd.attributes[1].offset, (unsigned long)vd.attributes[1].bufferIndex);
            CHECK(vd.layouts[GAL_VB_BASE].stepFunction == MTLVertexStepFunctionPerVertex && vd.layouts[GAL_VB_BASE].stepRate == 1,
                  "Metal 3：槽 %d 步进（%lu / %lu）≠ 每顶点 / 1", GAL_VB_BASE, (unsigned long)vd.layouts[GAL_VB_BASE].stepFunction, (unsigned long)vd.layouts[GAL_VB_BASE].stepRate);
        }
        CHECK(nxgal_test_pso_desc(&pg, 1) == nil, "Metal 3：unspec（基础管线）请求应返回空（没有特化层）");
    }
    // 5 个只差写掩码的键：全建成，且「管线现建」每条 1 行（父进程数行）
    nxgal_set_multisample(0, 0, 0);
    const uint32_t masks[5] = {0xf, 0x7, 0x3, 0x1, 0xe};
    for (int i = 0; i < 5; i++) {
        nxgal_set_color_masks(&masks[i], 1);
        id<MTLRenderPipelineState> p = gal_pso_get(&pg, NULL, NULL);
        CHECK(p != nil, "Metal 3：第 %d 条管线（写掩码 %#x）建不出", i, masks[i]);
    }
    CHECK(gal_pso_count() == 5, "Metal 3：管线表 %d 条 ≠ 5", gal_pso_count());
    // 反证 1：库里没有的片元函数 → 描述建不出（不是静默给一条空片元管线）
    gal_prog bad = pg; bad.fn[5] = gal_be_fn_desc(pg.fn[5].library, @"fs_missing");
    CHECK(nxgal_test_pso_desc(&bad, 0) == nil, "Metal 3：缺片元函数时描述应返回空");
    // 反证 2：没有顶点函数的描述 → gal_new_render_pso 返回空并带错误
    NSError *e = nil; id<MTLRenderPipelineState> nilp = gal_new_render_pso((id)[MTLRenderPipelineDescriptor new], &e);
    CHECK(nilp == nil && e != nil, "Metal 3：空描述应建失败（有管线 %d，有错误 %d）", nilp != nil, e != nil);
    // 计算：gal_be_compute_desc 出的 Metal 4 形态描述，Metal 3 要转成 MTLFunction + MTLComputePipelineDescriptor 再建（照记「管线现建：计算」）
    NSError *ce = nil;
    id<MTLComputePipelineState> cp = gal_new_compute_pso((id)gal_be_compute_desc(gal_be_fn_desc(pg.fn[1].library, @"cs_main"), nil), &ce);
    CHECK(cp != nil, "Metal 3：计算管线建不出（%s）", ce.localizedDescription.UTF8String);
    // 反证 3：库里没有的计算函数 → 空，不静默建一条
    NSError *ce2 = nil;
    CHECK(gal_new_compute_pso((id)gal_be_compute_desc(gal_be_fn_desc(pg.fn[1].library, @"cs_missing"), nil), &ce2) == nil && ce2 != nil,
          "Metal 3：缺计算函数应建失败");
    printf("  · 后端 %d；可特化 %d；管线表 %d 条\n", gal_be_kind(), gal_pso_can_specialize(), gal_pso_count());
    return g_fail ? 1 : 0;
}

// 真 GPU 编码：同一颜色 / 程序依次切换无附件、深度、模板、深度模板；每种格式必须独立建管线。
static int run_m3_ds(void) {
    gal_prog pg; uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    nxgal_set_topology(4);
    const int fmts[] = {F_D32Float, F_S8Uint, F_D32FloatS8Uint};
    const MTLPixelFormat wantd[] = {MTLPixelFormatDepth32Float, MTLPixelFormatInvalid, MTLPixelFormatDepth32Float_Stencil8};
    const MTLPixelFormat wants[] = {MTLPixelFormatInvalid, MTLPixelFormatStencil8, MTLPixelFormatDepth32Float_Stencil8};
    id<MTLRenderPipelineState> first = gal_pso_get(&pg, NULL, NULL);
    CHECK(first != nil, "无深度模板管线建成");
    id<MTLCommandQueue> q = [g_gdev newCommandQueue];
    id<MTLBuffer> vb = [g_gdev newBufferWithLength:48 options:MTLResourceStorageModeShared];
    const float verts[] = {-1,-1,1,0, 3,-1,1,0, -1,3,1,0};
    memcpy(vb.contents, verts, sizeof verts);
    for (int i = 0; i < 3; i++) {
        nxgal_tex_info di = {64,64,1,1,1,1,1,8,fmts[i],0,1,{2,3,4,5}};
        uint32_t ds = nxgal_tex_create(&di);
        CHECK(ds != 0, "附件 %d 创建成功", i);
        if (!ds) continue;
        nxgal_set_render_targets(&rt, 1, ds);
        MTLRenderPipelineDescriptor *d = nxgal_test_pso_desc(&pg, 0);
        CHECK(d.depthAttachmentPixelFormat == wantd[i], "附件 %d 深度格式 %lu ≠ %lu", i, (unsigned long)d.depthAttachmentPixelFormat, (unsigned long)wantd[i]);
        CHECK(d.stencilAttachmentPixelFormat == wants[i], "附件 %d 模板格式 %lu ≠ %lu", i, (unsigned long)d.stencilAttachmentPixelFormat, (unsigned long)wants[i]);
        id<MTLRenderPipelineState> p = gal_pso_get(&pg, NULL, NULL);
        CHECK(p != nil && p != first, "附件 %d 必须使用不同于无附件的管线", i);
        CHECK(gal_pso_get(&pg, NULL, NULL) == p, "附件 %d 相同键命中原管线", i);
        if (!p) continue;
        MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = gal_tex_get(rt)->tex;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        if (wantd[i]) { rp.depthAttachment.texture = gal_tex_get(ds)->tex; rp.depthAttachment.loadAction = MTLLoadActionClear; rp.depthAttachment.storeAction = MTLStoreActionDontCare; }
        if (wants[i]) { rp.stencilAttachment.texture = gal_tex_get(ds)->tex; rp.stencilAttachment.loadAction = MTLLoadActionClear; rp.stencilAttachment.storeAction = MTLStoreActionDontCare; }
        id<MTLCommandBuffer> cb = [q commandBuffer];
        id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
        [enc setRenderPipelineState:p];
        if (gal_fixed_vertex_stride()) [enc setVertexBuffer:vb offset:0 atIndex:GAL_VB_BASE];
        else [enc setVertexBuffer:vb offset:0 attributeStride:16 atIndex:GAL_VB_BASE];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        id<MTLBuffer> read = [g_gdev newBufferWithLength:64*64*4 options:MTLResourceStorageModeShared];
        id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
        [blit copyFromTexture:gal_tex_get(rt)->tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(64,64,1) toBuffer:read destinationOffset:0 destinationBytesPerRow:64*4 destinationBytesPerImage:64*64*4];
        [blit endEncoding]; [cb commit]; [cb waitUntilCompleted];
        CHECK(cb.status == MTLCommandBufferStatusCompleted && cb.error == nil, "附件 %d GPU 提交成功：%s", i, cb.error.localizedDescription.UTF8String);
        const uint8_t *pixels = read.contents;
        CHECK(pixels[(32*64+32)*4] == 255, "附件 %d 中心像素红值 %u ≠ 255", i, pixels[(32*64+32)*4]);
        unsigned bad = 0;
        const uint8_t red[] = {255,0,0,255};
        for (unsigned n = 0; n < 64*64; n++) bad += memcmp(pixels + n*4, red, 4) != 0;
        CHECK(!bad, "附件 %d 的 4096 个像素中有 %u 个不符", i, bad);
    }
    nxgal_set_render_targets(&rt, 1, 0);
    CHECK(gal_pso_get(&pg, NULL, NULL) == first, "去掉附件后恢复原无附件管线");
    CHECK(gal_pso_count() == 4, "4 类附件键应有 4 条管线，实得 %d", gal_pso_count());
    return g_fail ? 1 : 0;
}

// 通过 GAL 入口连续更新同一缓冲，第一次结果必须保留到第二次绘制之后。
static int run_direct(void) {
    static gal_prog pg;
    uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    for (int i = 0; i < 6; ++i) pg.size_buf_index[i] = -1;
    uint32_t prog = gal_prog_register_builtin(&pg);
    uint32_t buf = nxgal_buf_create(96, 0);
    if (!prog || !buf) return 2;
    nxgal_set_program(prog);
    nxgal_set_topology(4);
    const float black[4] = {0,0,0,1};
    nxgal_clear_color(0, 0, 1, 15, black);
    for (int side = 0; side < 2; ++side) {
        int stride = side ? 24 : 16;
        float vertices[18] = {0};
        for (int i = 0; i < 3; ++i) {
            float *v = vertices + i * (stride / 4);
            v[0] = i == 1 ? 3 : -1; v[1] = i == 2 ? 3 : -1;
            v[2 + side] = 1;
        }
        nxgal_buf_set_data(buf, 16, vertices, 3 * stride);
        nxgal_vbuf vb = {{buf, 16, 3 * stride, 0}, stride, 0};
        nxgal_set_vertex_buffers(&vb, 1);
        nxgal_rect sc = {side * 32, 0, 32, 64};
        nxgal_set_scissors(&sc, 1);
        nxgal_draw(3, 1, 0, 0);
        CHECK(gal_buf_prepass_ok(buf, 16, 3 * stride, 1, 0) == 2,
              "半区 %d 的顶点读取未登记到当前渲染通道", side);
    }
    // 末顶点的颜色到第 64 字节结束。只暴露 63 字节，即使底层缓冲够大也不能覆盖左半区。
    extern uint64_t gal_draw_count(void);
    CHECK(gal_draw_count() == 2, "两次正常绘制应各提交一次");
    nxgal_vbuf short_vb = {{buf, 16, 63, 0}, 24, 0};
    nxgal_set_vertex_buffers(&short_vb, 1);
    nxgal_rect left = {0, 0, 32, 64}; nxgal_set_scissors(&left, 1);
    nxgal_draw(3, 1, 0, 0);
    CHECK(gal_draw_count() == 2, "顶点区间少一字节时不得提交");
    uint8_t pixels[64*64][4] = {0};
    CHECK(nxgal_tex_get_data(rt, 0, 0, pixels, sizeof pixels) == sizeof pixels, "颜色读回长度错误");
    const uint8_t expected[2][4] = {{255,0,0,255}, {0,255,0,255}};
    unsigned bad[2] = {0};
    for (int n = 0; n < 64*64; ++n) {
        int side = (n % 64) / 32;
        bad[side] += memcmp(pixels[n], expected[side], 4) != 0;
    }
    for (int i = 0; i < 2; ++i) CHECK(!bad[i], "半区 %d 的 2048 个像素中 %u 个不符", i, bad[i]);
    nxgal_set_program(0);   // 内置程序由本测试的静态变量持有
    nxgal_buf_delete(buf); nxgal_tex_release(rt);
    return g_fail ? 1 : 0;
}

// 四条色带分别来自对齐 16 位、32 位、8 位和 GPU 拷贝到未对齐起点的 16 位索引。
static int run_indexed(void) {
    static gal_prog pg;
    uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    for (int i = 0; i < 6; ++i) pg.size_buf_index[i] = -1;
    uint32_t prog = gal_prog_register_builtin(&pg);
    uint32_t vb = nxgal_buf_create(208, 0), ib = nxgal_buf_create(32, 0), upload = nxgal_buf_create(16, 0);
    if (!prog || !vb || !ib || !upload) return 2;
    nxgal_set_program(prog);
    nxgal_set_topology(4);
    const float black[4] = {0,0,0,1};
    nxgal_clear_color(0, 0, 1, 15, black);
    const uint8_t colors[4][4] = {{255,0,0,255},{0,255,0,255},{255,255,0,255},{64,192,0,255}};
    float vertices[12][4];
    for (int i = 0; i < 12; ++i) {
        vertices[i][0] = i % 3 == 1 ? 3 : -1;
        vertices[i][1] = i % 3 == 2 ? 3 : -1;
        vertices[i][2] = colors[i/3][0] / 255.f;
        vertices[i][3] = colors[i/3][1] / 255.f;
    }
    nxgal_buf_set_data(vb, 16, vertices, sizeof vertices);
    nxgal_vbuf v = {{vb,16,sizeof vertices,0},16,0};
    nxgal_set_vertex_buffers(&v, 1);
    extern uint64_t gal_draw_count(void);
    // 使宽索引的高字节非零，截成 8 位或 16 位就会选错顶点。第三条保留正偏移。
    const int type[] = {1,2,0,1}, offset[] = {2,4,3,4}, bias[] = {-0x8100,-0x1020300,3,0};
    for (int k = 0; k < 4; ++k) {
        int bytes = 1 << type[k];
        uint8_t data[16] = {0};
        for (int i = 0; i < 3; ++i) {
            uint32_t index = 3*k + (2-i) - bias[k];
            memcpy(data + (1+i)*bytes, &index, bytes);
        }
        if (k == 3) {
            nxgal_buf_set_data(upload, 0, data, 8);
            nxgal_buf_copy(upload, ib, 0, offset[k], 8);
        } else nxgal_buf_set_data(ib, offset[k], data, 4*bytes);
        nxgal_buf_range r = {ib,offset[k],4*bytes,0};
        nxgal_set_index_buffer(&r, type[k]);
        nxgal_rect sc = {16*k,0,16,64}; nxgal_set_scissors(&sc, 1);
        nxgal_draw_indexed(3, 1, 1, bias[k], 0);
        CHECK(gal_draw_count() == (uint64_t)k + 1, "色带 %d 的 %d 位索引未提交", k, bytes*8);
        CHECK(gal_buf_prepass_ok(ib,offset[k]+bytes,3*bytes,1,0) == 2, "色带 %d 索引未登记", k);
        if (!gal_draw_count()) break; // 首次对齐绘制即未实现时，不进入旧版的索引转换管线。
    }
    uint64_t draws = gal_draw_count();
    if (draws == 4) {
        nxgal_rect left = {0,0,16,64}; nxgal_set_scissors(&left, 1);
        nxgal_buf_range r = {ib,4,7,0}; nxgal_set_index_buffer(&r,1);
        nxgal_draw_indexed(3,1,1,0,0);
        CHECK(gal_draw_count() == draws, "索引绑定短一字节仍提交");
        r.size = 8; nxgal_set_index_buffer(&r,1);
        nxgal_draw_indexed(3,1,1,-10,0);
        nxgal_draw_indexed(3,1,1,1,0);
        nxgal_draw_indexed(3,1,INT32_MAX,0,0);
        nxgal_draw_indexed(3,1,-1,0,0);
        CHECK(gal_draw_count() == draws, "索引或顶点越界仍提交");
        v.r.size--; nxgal_set_vertex_buffers(&v,1);
        nxgal_draw_indexed(3,1,1,0,0);
        CHECK(gal_draw_count() == draws, "末顶点短一字节仍提交");
    }
    nxgal_buf_delete(upload); nxgal_buf_delete(ib); nxgal_buf_delete(vb);
    uint8_t pixels[64][64][4] = {0};
    CHECK(nxgal_tex_get_data(rt,0,0,pixels,sizeof pixels) == sizeof pixels, "索引绘制读回长度不符");
    unsigned bad[4] = {0};
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x)
        bad[x/16] += memcmp(pixels[y][x], colors[x/16], 4) != 0;
    for (int k = 0; k < 4; ++k) CHECK(!bad[k], "索引色带 %d 的 1024 个像素中 %u 个不符", k, bad[k]);
    nxgal_set_program(0); nxgal_tex_release(rt);
    return g_fail ? 1 : 0;
}

// 在进程内验证 GAL 自己的离屏纹理，不挂系统显示层。
static void check_window(uint32_t rt, const uint8_t colors[4][4]) {
    nxgal_tex_info target = {96, 32, 1, 1, 1, 1, 1, 4, 36, 0, 1, {2,3,4,5}};
    uint32_t dst = nxgal_tex_create(&target);
    CHECK(dst && nxgal_window_render_to(dst) == -1, "首帧前离屏窗口应为空");
    if (!dst) return;
    nxgal_window_set_scaling(1, 1);
    // 源的前三条色带，裁成 48×24，按 2:1 放至 64×32，两侧各空 16 列。
    nxgal_crop crop = {0,48,8,32,1,0,0,2,1};
    nxgal_present(rt, &crop);
    uint8_t frame[24][48][4] = {0}, window[32][96][4] = {0};
    int w = 0, h = 0;
    int len = nxgal_screenshot(frame, sizeof frame, &w, &h);
    CHECK(w == 48 && h == 24 && len == sizeof frame, "定格尺寸 %d×%d，长度 %d", w, h, len);
    unsigned bad = 0;
    for (int y = 0; y < 24; ++y) for (int x = 0; x < 48; ++x) {
        const uint8_t *c = colors[2 - x / 16];
        const uint8_t bgra[] = {c[2],c[1],c[0],c[3]};
        bad += memcmp(frame[y][x], bgra, 4) != 0;
    }
    CHECK(!bad, "定格 1152 个像素中 %u 个不符", bad);
    int rc = nxgal_window_render_to(dst);
    CHECK(!rc, "离屏窗口绘制返回 %d", rc);
    if (!rc) {
        CHECK(nxgal_tex_get_data(dst,0,0,window,sizeof window) == sizeof window, "离屏窗口读回长度不符");
        bad = 0;
        for (int y = 0; y < 32; ++y) for (int x = 0; x < 96; ++x) {
            int band = x < 16 || x >= 80 ? 3 : 2 - ((x-16)*2+1)*3/128;
            bad += memcmp(window[y][x], colors[band], 4) != 0;
        }
        CHECK(!bad, "离屏窗口 3072 个像素中 %u 个不符", bad);
    }
    nxgal_tex_release(dst);
}

// 不挂到系统窗口。这里核对画布提交和排空，颜色由 check_window 单独读回。
static void check_layer(uint32_t rt) {
    CAMetalLayer *layer = [CAMetalLayer layer];
    layer.frame = CGRectMake(0, 0, 96, 32);
    layer.drawableSize = CGSizeMake(96, 32);
    nxgal_window_set_layer((__bridge void *)layer);
    uint64_t before[4], stats[4];
    nxgal_window_stats(before);
    for (int i = 0; i < 2; ++i) {
        nxgal_crop crop = {0,48,8,32,i,0,0,2,1};
        nxgal_window_set_min_interval(i ? 1.f / 60 : 0);
        nxgal_present(rt, &crop);
        for (int n = 0; n < 300; ++n) {
            nxgal_window_stats(stats);
            if (stats[1] >= before[1] + i + 1 || stats[3] != before[3]) break;
            usleep(10000);
        }
        CHECK(stats[1] == before[1] + i + 1, "第 %d 帧未交给画布，已提交 %llu 帧", i+1, (unsigned long long)(stats[1] - before[1]));
        if (stats[1] != before[1] + i + 1) break;
        CHECK(gal_present_drain(3000), "第 %d 帧出图队列未排空", i+1);
    }
    CHECK(stats[0] == before[0]+2 && stats[2] == before[2] && stats[3] == before[3], "两帧应全部定格，无顶掉或取不到画布");
    nxgal_window_set_layer(NULL);
}

// 同进程重开，第二轮改用坐标图，避免重复使用第一轮的程序和纹理。
static int reopen_layer(void) {
    int rc = nxgal_init(0);
    CHECK(!rc, "重开画布会话失败，返回 %d", rc);
    if (rc) return 1;
    uint64_t stats[4]; nxgal_window_stats(stats);
    CHECK(!(stats[0] | stats[1] | stats[2] | stats[3]) && !nxgal_display_interval_us(), "重开后仍有上轮出图统计");
    uint8_t frame[24][48][4] = {0};
    int w = 0, h = 0;
    CHECK(!nxgal_screenshot(frame, sizeof frame, &w, &h), "重开后仍能读到上一轮定格");
    nxgal_tex_info ti = {48,32,1,1,1,1,1,4,36,0,1,{2,3,4,5}};
    uint32_t rt = nxgal_tex_create(&ti);
    CHECK(rt, "重开后坐标图创建失败");
    if (rt) {
        uint8_t input[32][48][4];
        for (int y = 0; y < 32; ++y) for (int x = 0; x < 48; ++x) {
            uint8_t *p = input[y][x]; p[0] = x; p[1] = y; p[2] = 173; p[3] = 0;
        }
        nxgal_tex_set_data(rt, 0, 0, NULL, input, sizeof input);
        check_layer(rt);
        nxgal_tex_release(rt);
        CHECK(nxgal_screenshot(frame, sizeof frame, &w, &h) == sizeof frame && w == 48 && h == 24, "重开后的定格尺寸不符");
        unsigned bad = 0;
        for (int y = 0; y < 24; ++y) for (int x = 0; x < 48; ++x) {
            const uint8_t expected[] = {173, y + 8, 47 - x, 255};
            bad += memcmp(frame[y][x], expected, 4) != 0;
        }
        CHECK(!bad, "重开后 1152 个坐标点中 %u 个不符", bad);
    }
    CHECK(nxgal_shutdown_session() == 0, "第二轮画布会话未能正常退出");
    return g_fail ? 1 : 0;
}

// 计算参数：读写 SSBO、UBO、普通纹理采样、SSBO 长度表、2D 存储图像及 R8Uint 贴图缓冲读写；64 线程核对各资源对输出的影响。
static int run_compute(void) {
    static gal_prog pg;
    static gal_arg args[] = {
        {GAL_ARG_SSBO,0,7,0,1,1u<<0,0}, {GAL_ARG_SSBO,0,9,8,1,1u<<0,1},
        {GAL_ARG_UBO,0,4,16,1,1u<<0,0}, {GAL_ARG_TEX,0,11,24,1,1u<<0,0},
        {GAL_ARG_SMP,0,11,32,1,1u<<0,0}, {GAL_ARG_SIZES,0,0xffff,40,1,1u<<0,0},
        {GAL_ARG_IMG,0,12,48,1,1u<<0,0}, {GAL_ARG_BUFTEX,0,13,56,1,1u<<0,0},
        {GAL_ARG_BUFIMG,0,14,64,1,1u<<0,0},
    };
    (void)memset((void *)&pg,0,sizeof pg);
    NSError *error = nil;
    id<MTLLibrary> lib = fx_lib(g_gdev,@"m3compute",@(k_msl),&error);
    if (!lib) { printf("  ✗ 建计算着色器库失败：%s\n",error.localizedDescription.UTF8String); return 2; }
    pg.hash = 0x0000011500000013ull;
    pg.fn[0] = gal_be_fn_desc(lib,@"cs_args");
    pg.live = 1; pg.is_compute = 1; pg.threadgroup = MTLSizeMake(64,1,1);
    pg.args = args; pg.nargs = 9;
    pg.set_size[0] = pg.stage_set_size[0][0] = 72; pg.set_stages[0] = 1;
    for (int i = 0; i < 6; ++i) pg.size_buf_index[i] = -1;
    pg.size_buf_index[0] = 24;
    uint32_t prog = gal_prog_register_builtin(&pg);
    enum { N = 64 };
    uint32_t input = nxgal_buf_create(N*sizeof(uint32_t),0), output = nxgal_buf_create(N*sizeof(uint32_t),0), ubo = nxgal_buf_create(16,0);
    uint32_t src[N], got[N], bias = 17; for (uint32_t i=0;i<N;++i) src[i]=i*3+5;
    nxgal_tex_info ti = {1,1,1,1,1,1,1,4,36,0,1,{2,3,4,5}};
    uint32_t tex = nxgal_tex_create(&ti); uint8_t pixel[4] = {3,0,0,255};
    nxgal_sampler_info si = {1,1,1,0,2,2,0,8,{0},0,1000,0,1};
    uint32_t smp = nxgal_sampler_create(&si);
    nxgal_tex_info oi = {8,8,1,1,1,1,1,4,36,0,1,{2,3,4,5}};
    uint32_t image = nxgal_tex_create(&oi);
    uint32_t btbuf = nxgal_buf_create(N,0), bibuf = nxgal_buf_create(N,0), btex = 0, bimg = 0;
    uint8_t btdata[N]; memset(btdata,7,sizeof btdata);
    nxgal_tex_info bti = {N,1,1,1,1,1,1,1,2,0,9,{2,3,4,5}};
    btex = nxgal_tex_create(&bti); bimg = nxgal_tex_create(&bti);
    if (!prog || !input || !output || !ubo || !tex || !smp || !image || !btbuf || !bibuf || !btex || !bimg) return 2;
    nxgal_buf_set_data(input,0,src,sizeof src); nxgal_buf_set_data(ubo,0,&bias,sizeof bias); nxgal_buf_set_data(btbuf,0,btdata,sizeof btdata);
    nxgal_tex_set_data(tex,0,0,NULL,pixel,sizeof pixel);
    nxgal_buf_range btr = {btbuf,0,N,0}, bir = {bibuf,0,N,1};
    nxgal_tex_set_storage(btex,&btr); nxgal_tex_set_storage(bimg,&bir);
    CHECK(gal_tex_get(image)->tex && (gal_tex_get(image)->tex.usage & MTLTextureUsageShaderWrite), "存储图像没有 Metal 着色器写用途");
    CHECK(gal_tex_get(btex)->storage.buf == btbuf && gal_tex_get(btex)->tex, "只读 R8Uint 纹理缓冲未成功创建");
    CHECK(gal_tex_get(bimg)->storage.buf == bibuf && gal_tex_get(bimg)->tex && (gal_tex_get(bimg)->tex.usage & MTLTextureUsageShaderWrite), "可写 R8Uint 图像缓冲未成功创建");
    nxgal_buf_assign binds[] = {{7,{input,0,sizeof src,0}},{9,{output,0,sizeof got,1}}};
    nxgal_buf_assign ub = {4,{ubo,0,16,0}};
    nxgal_set_storage_buffers(binds,2); nxgal_set_uniform_buffers(&ub,1);
    nxgal_set_texture_sampler(0,11,tex,smp); nxgal_set_image(0,12,image);
    nxgal_set_texture_sampler(0,13,btex,0); nxgal_set_image(0,14,bimg);
    nxgal_set_program(prog);
    extern uint64_t g_disp_n[2];
    uint64_t dispatchBefore = g_disp_n[0];
    nxgal_dispatch(1,1,1);
    CHECK(g_disp_n[0] == dispatchBefore + 1, "Metal 3 计算参数预校验或绑定未进入实际派发（计数 %llu → %llu）", (unsigned long long)dispatchBefore, (unsigned long long)g_disp_n[0]);
    CHECK(nxgal_buf_get_data(output,0,sizeof got,got)==0,"Metal 3 计算输出读回失败");
    for (uint32_t i=0;i<N;++i) CHECK(got[i]==src[i]+27,"计算元素 %u：期望 %u，实际 %u",i,src[i]+27,got[i]);
    uint8_t imagePixels[8][8][4]; CHECK(nxgal_tex_get_data(image,0,0,imagePixels,sizeof imagePixels)==sizeof imagePixels,"计算图像读回长度不符");
    unsigned imageBad=0; for (int i=0;i<64;++i) { const uint8_t blue[] = {0,0,255,255}; imageBad += memcmp(imagePixels[i/8][i%8],blue,4)!=0; }
    CHECK(!imageBad,"计算存储图像 64 个像素中 %u 个不符",imageBad);
    uint8_t bufImagePixels[N]; CHECK(nxgal_buf_get_data(bibuf,0,N,bufImagePixels)==0,"计算图像缓冲读回失败");
    unsigned bufImageBad=0; for (int i=0;i<N;++i) bufImageBad += bufImagePixels[i]!=90;
    CHECK(!bufImageBad,"计算图像缓冲 64 个字节中 %u 个不符",bufImageBad);
    nxgal_buf_assign missing = {9,{0,0,0,1}}; nxgal_set_storage_buffers(&missing,1);
    nxgal_dispatch(1,1,1);
    uint32_t after[N]; CHECK(nxgal_buf_get_data(output,0,sizeof after,after)==0,"缺失输出后的保护读回失败");
    CHECK(!memcmp(after,got,sizeof got),"缺失可写 SSBO 时派发仍改动了输出");
    nxgal_set_program(0); nxgal_set_texture_sampler(0,13,0,0); nxgal_set_image(0,12,0); nxgal_set_image(0,14,0);
    nxgal_sampler_release(smp); nxgal_tex_release(tex); nxgal_tex_release(image); nxgal_tex_release(btex); nxgal_tex_release(bimg);
    nxgal_buf_delete(input); nxgal_buf_delete(output); nxgal_buf_delete(ubo); nxgal_buf_delete(btbuf); nxgal_buf_delete(bibuf);
    return g_fail ? 1 : 0;
}

static int run_ubo_lengths(void) {
    static gal_prog pg;
    static gal_arg args[] = {
        {GAL_ARG_SSBO,0,15,0,1,1u<<0,0},
        {GAL_ARG_UBOLEN,0,0xffff,8,1,1u<<0,16},
        {GAL_ARG_UBO,0,4,16,1,1u<<0,0},
        {GAL_ARG_UBOLEN,0,0xffff,24,1,1u<<0,12},
    };
    (void)memset((void *)&pg,0,sizeof pg);
    NSError *error = nil;
    id<MTLLibrary> lib = fx_lib(g_gdev,@"m3ubo-lengths",@(k_msl),&error);
    if (!lib) { printf("  ✗ 建常量长度表着色器库失败：%s\n",error.localizedDescription.UTF8String); return 2; }
    pg.hash = 0x0000011500000014ull;
    pg.fn[0] = gal_be_fn_desc(lib,@"cs_lengths");
    pg.live = 1; pg.is_compute = 1; pg.threadgroup = MTLSizeMake(1,1,1);
    pg.args = args; pg.nargs = 4;
    pg.set_size[0] = pg.stage_set_size[0][0] = 32; pg.set_stages[0] = 1;
    for (int i = 0; i < 6; ++i) pg.size_buf_index[i] = -1;
    uint32_t prog = gal_prog_register_builtin(&pg);
    uint32_t output = nxgal_buf_create(16,0), ubo4 = nxgal_buf_create(32,0), ubo5 = nxgal_buf_create(31,0);
    uint32_t ubo11 = nxgal_buf_create(70000,0), bias = 0x13579bdf;
    if (!prog || !output || !ubo4 || !ubo5 || !ubo11 || !bias) return 2;
    uint8_t ubo4_data[16] = {0}, ubo5_data[17] = {0};
    uint8_t *ubo11_data = calloc(70000,1);
    if (!ubo11_data) return 2;
    memcpy(ubo4_data,&bias,sizeof bias); memcpy(ubo5_data,&bias,sizeof bias); memcpy(ubo11_data,&bias,sizeof bias);
    nxgal_buf_set_data(ubo4,0,ubo4_data,sizeof ubo4_data);
    nxgal_buf_set_data(ubo5,0,ubo5_data,sizeof ubo5_data);
    nxgal_buf_set_data(ubo11,0,ubo11_data,70000); free(ubo11_data);
    nxgal_buf_assign out = {15,{output,0,16,1}};
    nxgal_buf_assign binds[] = {{4,{ubo4,0,16,0}},{5,{ubo5,0,17,0}},{11,{ubo11,0,65537,0}}};
    nxgal_set_storage_buffers(&out,1); nxgal_set_uniform_buffers(binds,3); nxgal_set_program(prog);
    extern uint64_t g_disp_n[2];
    for (int pass = 0; pass < 3; ++pass) {
        if (pass == 1) {
            // 只更新绑定：同一命令会话里，新长度表必须看到新的范围长度。
            nxgal_buf_assign changed[] = {{4,{ubo4,0,32,0}},{5,{ubo5,0,31,0}},{11,{ubo11,0,70000,0}}};
            nxgal_set_uniform_buffers(changed,3);
        } else if (pass == 2) {
            // 未绑定项的长度必须为零；另两个项继续使用当前绑定长度。
            nxgal_buf_assign missing = {5,{0,0,0,0}}; nxgal_set_uniform_buffers(&missing,1);
        }
        uint64_t before = g_disp_n[0];
        nxgal_dispatch(1,1,1);
        CHECK(g_disp_n[0] == before+1,"常量长度表第 %d 次派发未执行（%llu → %llu）",pass+1,(unsigned long long)before,(unsigned long long)g_disp_n[0]);
        uint32_t got[4] = {0}; CHECK(nxgal_buf_get_data(output,0,sizeof got,got)==0,"常量长度表第 %d 次读回失败",pass+1);
        const uint32_t expected[3][4] = {{1,2,4096,bias},{2,2,4096,bias},{2,0,4096,bias}};
        CHECK(!memcmp(got,expected[pass],sizeof got),"常量长度表第 %d 次结果不符：[%u,%u,%u,%08x]，期望 [%u,%u,%u,%08x]",pass+1,got[0],got[1],got[2],got[3],expected[pass][0],expected[pass][1],expected[pass][2],expected[pass][3]);
    }
    nxgal_set_program(0); nxgal_buf_delete(output); nxgal_buf_delete(ubo4); nxgal_buf_delete(ubo5); nxgal_buf_delete(ubo11);
    return g_fail ? 1 : 0;
}

static int run_arrays(void) {
    static gal_prog pg;
    static gal_arg args[] = {
        {GAL_ARG_TEX,2,7,0,2,1u<<5,0}, {GAL_ARG_SMP,2,7,16,2,1u<<5,0},
        {GAL_ARG_TEX,4,7,0,2,1u<<5,0}, {GAL_ARG_SMP,4,7,16,2,1u<<5,0},
    };
    uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    pg.hash += 3;
    pg.fn[5] = gal_be_fn_desc(pg.fn[1].library, @"fs_pairs");
    for (int i = 0; i < 6; ++i) pg.size_buf_index[i] = -1;
    pg.args = args; pg.nargs = 4;
    for (int s = 2; s <= 4; s += 2) {
        pg.set_size[s] = pg.stage_set_size[5][s] = 32;
        pg.set_stages[s] = 1u << 5;
    }
    uint32_t prog = gal_prog_register_builtin(&pg);
    // 横坐标 1.25：重复寻址取左列，钳位取右列。独立集和普通集使用同一绑定号。
    const float vertices[] = {-1,-1,1.25f,.5f, 3,-1,1.25f,.5f, -1,3,1.25f,.5f};
    uint32_t buf = nxgal_buf_create(sizeof vertices,0);
    nxgal_sampler_info si = {1,1,1,0,2,2,0,8,{0},0,1000,0,1};
    uint32_t repeat = nxgal_sampler_create(&si);
    si.addr_u = 2;
    uint32_t clamp = nxgal_sampler_create(&si);
    uint32_t common = nxgal_tarr_create(2,0,0), separate = nxgal_tarr_create(2,0,0);
    uint32_t short_arr = nxgal_tarr_create(1,0,0);
    if (!prog || !buf || !repeat || !clamp || !common || !separate || !short_arr) return 2;
    nxgal_tex_info ti = {2,1,1,1,1,1,1,4,36,0,1,{2,3,4,5}};
    uint32_t tex[3];
    const uint8_t data[3][8] = {{21,0,0,255, 47,0,0,255},{93,0,0,255, 119,0,0,255},{165,0,0,255, 191,0,0,255}};
    for (int i = 0; i < 3; ++i) {
        tex[i] = nxgal_tex_create(&ti); if (!tex[i]) return 2;
        nxgal_tex_set_data(tex[i],0,0,NULL,data[i],8);
    }
    nxgal_tarr_set_textures(common,0,tex,2);
    nxgal_tarr_set_samplers(common,0,(uint32_t[]){repeat,clamp},2);
    nxgal_tarr_set_textures(separate,0,tex+1,2);
    nxgal_tarr_set_samplers(separate,0,(uint32_t[]){clamp,repeat},2);
    nxgal_tarr_set_textures(short_arr,0,tex,1);
    nxgal_tarr_set_samplers(short_arr,0,&repeat,1);
    nxgal_set_texture_array(5,7,common);
    nxgal_set_texture_array_separate(5,4,separate);
    nxgal_buf_set_data(buf,0,vertices,sizeof vertices);
    nxgal_vbuf vb = {{buf,0,sizeof vertices,0},16,0}; nxgal_set_vertex_buffers(&vb,1);
    nxgal_set_program(prog); nxgal_set_topology(4);
    const float black[] = {0,0,0,1}; nxgal_clear_color(0,0,1,15,black);
    extern uint64_t gal_draw_count(void);
    for (int k = 0; k < 8; ++k) {
        switch (k) {
            case 1: nxgal_tarr_set_textures(separate,1,tex,1); break;
            case 2: nxgal_tarr_set_samplers(separate,1,&clamp,1); break;
            case 3: nxgal_set_texture_array_separate(5,4,0); break;
            case 4: nxgal_set_texture_array_separate(5,4,short_arr); break;
            case 5:
                nxgal_set_texture_array_separate(5,4,separate);
                nxgal_tarr_set_samplers(separate,1,(uint32_t[]){0},1); break;
            case 6: nxgal_tarr_set_samplers(separate,1,&clamp,1); args[3].offset = 8; break;
            case 7: args[3].offset = 24; break;
        }
        nxgal_rect sc = {k*8,0,8,64}; nxgal_set_scissors(&sc,1);
        nxgal_draw(3,1,0,0);
        CHECK(gal_draw_count() == (uint64_t)(k < 4 ? k+1 : 4), "数组色带 %d 提交次数不符", k);
        if (!k) for (int j = 0; j < 3; ++j)
            CHECK(gal_pass_tex_used(gal_tex_get(tex[j])->root), "数组纹理 %d 未登记", j);
    }
    args[3].offset = 16;
    nxgal_tarr_release(common); nxgal_tarr_release(separate); nxgal_tarr_release(short_arr);
    nxgal_sampler_release(repeat); nxgal_sampler_release(clamp);
    for (int j = 0; j < 3; ++j) nxgal_tex_release(tex[j]);
    nxgal_buf_delete(buf);
    const uint8_t expected[][4] = {{21,119,165,119},{21,119,21,119},{21,119,47,119},{21,119,119,21},
                                   {0,0,0,255},{0,0,0,255},{0,0,0,255},{0,0,0,255}};
    uint8_t pixels[64*64][4] = {0}; unsigned bad[8] = {0};
    CHECK(nxgal_tex_get_data(rt,0,0,pixels,sizeof pixels) == sizeof pixels, "数组读回长度不符");
    for (int i = 0; i < 4096; ++i) {
        int band = i%64/8;
        bad[band] += memcmp(pixels[i],expected[band],4) != 0;
    }
    for (int k = 0; k < 8; ++k) CHECK(!bad[k], "数组色带 %d 的 512 个像素中 %u 个不符", k, bad[k]);
    nxgal_set_program(0); nxgal_tex_release(rt);
    return g_fail ? 1 : 0;
}

// 同一集的长度表按反射合并为一条参数，两个阶段在同一槽接收不同绑定。
static int run_storage(void) {
    static gal_prog pg;
    static gal_arg args[] = {
        {GAL_ARG_SSBO,1,7,0,1,1u<<1,0}, {GAL_ARG_SSBO,1,9,0,1,1u<<5,0},
        {GAL_ARG_SIZES,1,0xffff,8,1,(1u<<1)|(1u<<5),0},
    };
    uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    pg.hash += 2;
    pg.fn[1] = gal_be_fn_desc(pg.fn[1].library, @"vs_storage");
    pg.fn[5] = gal_be_fn_desc(pg.fn[1].library, @"fs_storage");
    for (int i = 0; i < 6; ++i) pg.size_buf_index[i] = -1;
    pg.size_buf_index[1] = pg.size_buf_index[5] = 24;
    pg.args = args; pg.nargs = 3;
    pg.set_size[1] = pg.stage_set_size[1][1] = pg.stage_set_size[5][1] = 16;
    pg.set_stages[1] = (1u<<1)|(1u<<5);
    uint32_t prog = gal_prog_register_builtin(&pg);
    const float vertices[] = {-1,-1,0,0, 3,-1,0,0, -1,3,0,0};
    uint32_t vb = nxgal_buf_create(sizeof vertices,0), vs = nxgal_buf_create(80,0), fs = nxgal_buf_create(80,0);
    if (!prog || !vb || !vs || !fs) return 2;
    nxgal_buf_set_data(vb,0,vertices,sizeof vertices);
    nxgal_vbuf v = {{vb,0,sizeof vertices,0},16,0}; nxgal_set_vertex_buffers(&v,1);
    nxgal_set_program(prog); nxgal_set_topology(4);
    const float black[] = {0,0,0,1}; nxgal_clear_color(0,0,1,15,black);
    const uint32_t red[] = {37,81,125}, green[] = {151,197,243};
    extern uint64_t gal_draw_count(void);
    for (int k = 0; k < 4; ++k) {
        int vo = k == 2 ? 32 : 16;
        nxgal_buf_assign bindings[] = {{7,{vs,vo,4 + 4*k,0}}, {9,{fs,16,32 - 4*k,k == 3}}};
        if (k < 3) {
            nxgal_buf_set_data(vs,vo,&red[k],4);
            nxgal_buf_set_data(fs,16,&green[k],4);
        }
        nxgal_set_storage_buffers(bindings,2);
        nxgal_rect sc = {k*16,0,16,64}; nxgal_set_scissors(&sc,1);
        nxgal_draw(3,1,0,0);
        if (k == 3) CHECK(gal_draw_count() == 3, "可写存储缓冲不应复用只读绑定");
        else {
            CHECK(gal_draw_count() == (uint64_t)k+1, "存储色带 %d 未提交", k);
            CHECK(gal_buf_prepass_ok(vs,vo,4,1,0) == 2 && gal_buf_prepass_ok(fs,16,4,1,0) == 2,
                  "存储色带 %d 读取未登记", k);
        }
    }
    nxgal_buf_delete(vb); nxgal_buf_delete(vs); nxgal_buf_delete(fs);
    const uint8_t expected[][4] = {{37,151,68,255},{81,197,64,255},{125,243,60,255},{0,0,0,255}};
    uint8_t pixels[64*64][4] = {0}; unsigned bad[4] = {0};
    CHECK(nxgal_tex_get_data(rt,0,0,pixels,sizeof pixels) == sizeof pixels, "存储缓冲绘制读回长度不符");
    for (int i = 0; i < 4096; ++i) {
        int k = i%64/16;
        bad[k] += memcmp(pixels[i],expected[k],4) != 0;
    }
    for (int k = 0; k < 4; ++k) CHECK(!bad[k], "存储色带 %d 的 1024 个像素中 %u 个不符", k, bad[k]);
    nxgal_set_program(0); nxgal_tex_release(rt);
    return g_fail ? 1 : 0;
}

static int run_args(int window) {
    static gal_prog pg;
    static gal_arg args[] = {
        {GAL_ARG_UBO, 0, 3, 0, 1, (1u << 1) | (1u << 5), 0},
        {GAL_ARG_TEX, 2, 7, 0, 1, 1u << 5, 0},
        {GAL_ARG_SMP, 2, 7, 8, 1, 1u << 5, 0},
    };
    uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    pg.hash++;
    pg.fn[1] = gal_be_fn_desc(pg.fn[1].library, @"vs_sample");
    pg.fn[5] = gal_be_fn_desc(pg.fn[1].library, @"fs_sample");
    for (int i = 0; i < 6; ++i) pg.size_buf_index[i] = -1;
    pg.args = args; pg.nargs = 3;
    pg.set_size[0] = pg.stage_set_size[1][0] = pg.stage_set_size[5][0] = 8;
    pg.set_size[2] = pg.stage_set_size[5][2] = 16;
    pg.set_stages[0] = (1u << 1) | (1u << 5);
    pg.set_stages[2] = 1u << 5;
    uint32_t prog = gal_prog_register_builtin(&pg);
    const float vertices[] = {-1,-1,.25f,.5f, 3,-1,.25f,.5f, -1,3,.25f,.5f};
    uint32_t buf = nxgal_buf_create(sizeof vertices, 0), ubo = nxgal_buf_create(64, 0);
    nxgal_sampler_info si = {1,1,1,2,2,2,0,8,{0},0,1000,0,1};
    uint32_t smp = nxgal_sampler_create(&si);
    nxgal_tex_info ti = {2,1,1,1,1,1,1,4,36,0,1,{2,3,4,5}};
    uint32_t tex[] = {nxgal_tex_create(&ti), nxgal_tex_create(&ti)};
    if (!prog || !buf || !ubo || !smp || !tex[0] || !tex[1]) return 2;
    // 顶点用常量选列，片元用同一常量选通道。两张纹理的右列绿色都与左列不同。
    const uint8_t data[2][8] = {{96,128,32,255, 255,64,255,255}, {32,192,64,255, 0,224,255,255}};
    for (int i = 0; i < 2; ++i) nxgal_tex_set_data(tex[i], 0, 0, NULL, data[i], 8);
    nxgal_buf_set_data(buf, 0, vertices, sizeof vertices);
    nxgal_vbuf vb = {{buf,0,sizeof vertices,0},16,0}; nxgal_set_vertex_buffers(&vb, 1);
    nxgal_buf_assign ua = {3,{ubo,16,16,0}}; nxgal_set_uniform_buffers(&ua, 1);
    nxgal_set_program(prog); nxgal_set_topology(4);
    const float black[] = {0,0,0,1}; nxgal_clear_color(0,0,1,15,black);
    extern uint64_t gal_draw_count(void);
    for (int i = 0; i < 4; ++i) {
        uint32_t tid = tex[i >= 2];
        const float tint[] = {i == 0, i != 0, 0, 1};
        if (i < 2) nxgal_buf_set_data(ubo,16,tint,sizeof tint);
        nxgal_set_texture_sampler(5,7,tid,i == 3 ? 0 : smp);
        nxgal_rect sc = {16*i,0,16,64}; nxgal_set_scissors(&sc,1);
        nxgal_draw(3,1,0,0);
        if (i < 3) {
            CHECK(gal_draw_count() == (uint64_t)i + 1, "色带 %d 未提交", i);
            CHECK(gal_buf_prepass_ok(ubo,16,16,1,0) == 2 && gal_pass_tex_used(gal_tex_get(tid)->root), "色带 %d 资源漏登记", i);
        } else CHECK(gal_draw_count() == 3, "采样器缺失时不能复用旧绑定");
    }
    nxgal_sampler_release(smp); nxgal_tex_release(tex[0]); nxgal_tex_release(tex[1]);
    nxgal_buf_delete(ubo); nxgal_buf_delete(buf);
    uint8_t pixels[64*64][4] = {0};
    CHECK(nxgal_tex_get_data(rt,0,0,pixels,sizeof pixels) == sizeof pixels, "参数集绘制读回长度错误");
    const uint8_t expected[4][4] = {{96,0,0,255},{0,64,0,255},{0,224,0,255},{0,0,0,255}};
    unsigned bad[4] = {0};
    for (int n = 0; n < 64*64; ++n) {
        int band = n % 64 / 16;
        bad[band] += memcmp(pixels[n], expected[band], 4) != 0;
    }
    for (int i = 0; i < 4; ++i) CHECK(!bad[i], "色带 %d 的 1024 个像素中 %u 个不符", i, bad[i]);
    if (window) check_window(rt, expected);
    if (window == 2) check_layer(rt);
    nxgal_set_program(0); nxgal_tex_release(rt);
    if (window == 2) CHECK(nxgal_shutdown_session() == 0, "画布会话未能正常退出");
    return g_fail ? 1 : 0;
}

static int run_stride(void) {
    gal_prog pg; uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    nxgal_set_topology(4);
    BOOL fixed = gal_fixed_vertex_stride();
    const int strides[] = {16, 24, 16};
    id<MTLRenderPipelineState> first = nil;
    for (int i = 0; i < 3; ++i) {
        nxgal_vbuf vb = {0}; vb.stride = strides[i];
        g_gs.dirty &= ~GS_PSO;
        nxgal_set_vertex_buffers(&vb, 1);
        if (i) CHECK(!!(g_gs.dirty & GS_PSO) == fixed, "切换至步长 %d 时重选管线状态错误", strides[i]);
        MTLRenderPipelineDescriptor *d = nxgal_test_pso_desc(&pg, 0);
        NSUInteger got = d.vertexDescriptor.layouts[GAL_VB_BASE].stride;
        NSUInteger want = fixed ? (NSUInteger)strides[i] : MTLBufferLayoutStrideDynamic;
        CHECK(got == want, "步长 %lu ≠ %lu", (unsigned long)got, (unsigned long)want);
        id<MTLRenderPipelineState> p = gal_pso_get(&pg, NULL, NULL);
        CHECK(p != nil, "步长 %d 建管线失败", strides[i]);
        if (!i) first = p;
        else CHECK((p == first) == (!fixed || i == 2), "切换至步长 %d 时管线复用错误", strides[i]);
    }
    CHECK(gal_pso_count() == (fixed ? 2 : 1), "两种步长的管线数错误，实得 %d", gal_pso_count());
    return g_fail ? 1 : 0;
}

static int run_m3_async(void) {
    CHECK(gal_be_kind() == GAL_BE_MTL3, "后端 %d ≠ Metal 3", gal_be_kind());
    gal_prog pg; uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    nxgal_set_topology(4);
    uint32_t mask = 0xf; nxgal_set_color_masks(&mask, 1);
    id d = nxgal_test_pso_desc(&pg, 0);
    CHECK(d != nil, "Metal 3 异步：描述为空");
    id<MTLRenderPipelineState> hit = nil;
    gal_pso_job *j = gal_new_render_pso_async(d, &hit);
    CHECK(j != NULL && hit == nil, "Metal 3 异步：应立即给作业（有作业 %d，有命中 %d）", j != NULL, hit != nil);
    if (!j) return 1;
    id<MTLRenderPipelineState> p = gal_pso_job_wait(j);
    CHECK(p != nil, "Metal 3 异步：等取管线为空");
    return g_fail ? 1 : 0;
}

static int run_m4(void) {
    CHECK(gal_be_kind() == GAL_BE_MTL4, "后端 %d ≠ Metal 4", gal_be_kind());
    CHECK(gal_pso_can_specialize() == 1, "Metal 4 下 gal_pso_can_specialize 应为真，实得 %d", gal_pso_can_specialize());
    gal_prog pg; uint32_t rt = 0;
    if (!pso_fixture(&pg, &rt)) return 2;
    nxgal_set_topology(4);
    uint32_t mask = 0xf; nxgal_set_color_masks(&mask, 1);
    nxgal_blend off; memset(&off, 0, sizeof off); off.color_op = off.alpha_op = 1; off.color_src = off.alpha_src = 2; off.color_dst = off.alpha_dst = 1;
    nxgal_set_blend(0, &off);
    id d = nxgal_test_pso_desc(&pg, 0);
    CHECK(d != nil, "Metal 4：pso_desc 返回空");
    CHECK(d && ![d isKindOfClass:[MTLRenderPipelineDescriptor class]], "Metal 4：描述不该是 Metal 3 的 MTLRenderPipelineDescriptor");
    CHECK(d && [d respondsToSelector:@selector(vertexFunctionDescriptor)], "Metal 4：描述没有 vertexFunctionDescriptor");
    uint64_t s0 = gal_pso_spec_count();
    id<MTLRenderPipelineState> p = gal_pso_get(&pg, NULL, NULL);
    CHECK(p != nil, "Metal 4：基础管线 + 特化建不出");
    CHECK(gal_pso_spec_count() > s0, "Metal 4：没有走特化（计数 %llu → %llu）", (unsigned long long)s0, (unsigned long long)gal_pso_spec_count());
    printf("  · 后端 %d；可特化 %d；特化计数 %llu\n", gal_be_kind(), gal_pso_can_specialize(), (unsigned long long)gal_pso_spec_count());
    return g_fail ? 1 : 0;
}

static int run_child(const char *mode) {
    if (nxgal_init(0)) { printf("初始化失败\n"); return 3; }
    int rc;
    @autoreleasepool {
        if (!strcmp(mode, "m3")) rc = run_m3();
        else if (!strcmp(mode, "m3async")) rc = run_m3_async();
        else if (!strcmp(mode, "m3ds")) rc = run_m3_ds();
        else if (!strcmp(mode, "m3stride")) rc = run_stride();
        else if (!strcmp(mode, "m3indexed")) rc = run_indexed();
        else if (!strcmp(mode, "m3direct")) rc = run_direct();
        else if (!strcmp(mode, "m3compute")) rc = run_compute();
        else if (!strcmp(mode, "m3ubo-lengths")) rc = run_ubo_lengths();
        else if (!strcmp(mode, "m3arrays")) rc = run_arrays();
        else if (!strcmp(mode, "m3storage")) rc = run_storage();
        else if (!strcmp(mode, "m3args")) rc = run_args(0);
        else if (!strcmp(mode, "m3window")) rc = run_args(1);
        else if (!strcmp(mode, "m3layer")) {
            rc = run_args(2);
            if (!rc) rc = reopen_layer();
        }
        else rc = run_m4();
    }
    printf("%s：%d / %d 项通过\n", rc ? "失败" : "通过", g_checks - g_fail, g_checks);
    return rc;
}

// ---------- 父进程：起子进程、原样抄日志、按期望核后端 / 行数 ----------
static int count_sub(const char *s, const char *sub) {
    int n = 0; size_t l = strlen(sub);
    for (const char *p = s; (p = strstr(p, sub)); p += l) n++;
    return n;
}

static void run_case(const char *title, const char *be, const char *mode, int idx, int want_builds, int want_compute, int want_async) {
    printf("· %s\n", title);
    char self[4096]; uint32_t sz = sizeof self;
    if (_NSGetExecutablePath(self, &sz)) { g_checks++; g_fail++; printf("  ✗ 取本可执行文件路径失败\n"); return; }
    char log[4096]; snprintf(log, sizeof log, "%s/t_m3pso_%d.log", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", idx);
    int fd = open(log, O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0) { g_checks++; g_fail++; printf("  ✗ 建日志失败：%s\n", log); return; }
    pid_t pid = fork();
    if (pid == 0) {
        dup2(fd, 1); dup2(fd, 2); close(fd);
        if (be) setenv("NXGAL_BE", be, 1); else unsetenv("NXGAL_BE");
        unsetenv("NXGAL_PSO_ASYNC"); unsetenv("NXGAL_PSO_SPECIALIZE");
        execl(self, self, "--child", mode, (char *)NULL);
        _exit(127);
    }
    close(fd);
    int st = 0; waitpid(pid, &st, 0);
    int code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
    char all[65536] = {0}; size_t tot = 0; FILE *f = fopen(log, "r");
    if (f) { size_t n; while ((n = fread(all + tot, 1, sizeof all - 1 - tot, f)) > 0) tot += n; all[tot] = 0; fclose(f); }
    unlink(log);
    int nb = count_sub(all, "管线现建：顶点");
    int nc = count_sub(all, "管线现建：计算");
    int has_async = strstr(all, "异步）") != NULL;
    { char *p = all, *q; while (p && *p) { if ((q = strchr(p, '\n'))) *q = 0; printf("    %s\n", p); p = q ? q + 1 : NULL; } }
    CHECK(code == 0, "子进程退出码 %d（期望 0）", code);
    if (be && !strcmp(be, "mtl3")) CHECK(strstr(all, "后端：Metal 3（强制）") != NULL, "日志缺「后端：Metal 3（强制）」一行");
    CHECK(nb == want_builds, "「管线现建：顶点」%d 行 ≠ 手算 %d 行", nb, want_builds);
    CHECK(nc == want_compute, "「管线现建：计算」%d 行 ≠ 手算 %d 行", nc, want_compute);
    if (want_async) CHECK(has_async, "异步现建的行没有「异步」标注");
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 3 && !strcmp(argv[1], "--child")) return run_child(argv[2]);
    // 强制 Metal 3：5 条同步现建各 1 行；异步：1 行；Metal 4：基础管线 1 行（特化不计现建）
    run_case("NXGAL_BE=mtl3：完整描述、无特化、5 条管线键", "mtl3", "m3", 1, 5, 1, 0);
    run_case("NXGAL_BE=mtl3：异步现建（老 completionHandler）", "mtl3", "m3async", 2, 1, 0, 1);
    run_case("NXGAL_BE=mtl3：深度 / 模板附件与 GPU 绘制", "mtl3", "m3ds", 4, 4, 0, 0);
    run_case("NXGAL_BE=mtl3：步长切换与管线复用", "mtl3", "m3stride", 5, gal_fixed_vertex_stride() ? 2 : 1, 0, 0);
    run_case("NXGAL_BE=mtl3：双色三角形与顶点区间", "mtl3", "m3direct", 6, gal_fixed_vertex_stride() ? 2 : 1, 0, 0);
    run_case("NXGAL_BE=mtl3：索引宽度、顶点偏移与区间", "mtl3", "m3indexed", 9, 1, 0, 0);
    run_case("NXGAL_BE=mtl3：计算参数只读输入与可写输出", "mtl3", "m3compute", 12, 0, 1, 0);
    run_case("NXGAL_BE=mtl3：计算常量缓冲长度表", "mtl3", "m3ubo-lengths", 13, 0, 1, 0);
    run_case("NXGAL_BE=mtl3：纹理和采样器数组", "mtl3", "m3arrays", 11, 1, 0, 0);
    run_case("NXGAL_BE=mtl3：双阶段存储缓冲与长度表", "mtl3", "m3storage", 10, 1, 0, 0);
    run_case("NXGAL_BE=mtl3：常量、纹理和采样器", "mtl3", "m3args", 7, 1, 0, 0);
    run_case("NXGAL_BE=mtl3：定格翻转和窗口缩放", "mtl3", "m3window", 8, 3, 0, 0);
    run_case("不设 NXGAL_BE：Metal 4 主路径（基础管线 + 特化）", NULL, "m4", 3, 1, 0, 0);
    printf("%s：%d / %d 项通过\n", g_fail ? "失败" : "通过", g_checks - g_fail, g_checks);
    return g_fail ? 1 : 0;
}

GAL_MTL4_ZONE_END
