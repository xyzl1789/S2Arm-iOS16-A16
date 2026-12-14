// SPDX-License-Identifier: Apache-2.0
// 独立真机测试。参数为宿主的 Probe.metallib 和 gal_helpers/m3 目录。
// 实际加载离线库，不用运行时源码替代。离屏读回只验证采样前后的纹理，不含系统合成。
#import "../../nvn/gfx/nvn/nvn_legacy.h"
#include <stdio.h>
#include <unistd.h>

#define CHECK(...) do { if (!(__VA_ARGS__)) { fprintf(stderr, "检查失败，第 %d 行：%s\n", __LINE__, #__VA_ARGS__); return 1; } } while (0)

enum { Width = 96, Height = 28 };

static id<MTLLibrary> load(id<MTLDevice> dev, NSString *path) {
    NSError *error = nil;
    id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:path] error:&error];
    if (!lib) NSLog(@"加载失败 %@：%@", path.lastPathComponent, error);
    return lib;
}

static id<MTLRenderPipelineState> pipeline(id<MTLDevice> dev, id<MTLLibrary> lib, NSString *vs, NSString *fs) {
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:vs];
    pd.fragmentFunction = [lib newFunctionWithName:fs];
    if (!pd.vertexFunction || !pd.fragmentFunction) return nil;
    pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    NSError *error = nil;
    id<MTLRenderPipelineState> state = [dev newRenderPipelineStateWithDescriptor:pd error:&error];
    if (!state) NSLog(@"管线失败 %@：%@", fs, error);
    return state;
}

static MTLRenderPassDescriptor *pass(id<MTLTexture> target) {
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = target;
    p.colorAttachments[0].loadAction = MTLLoadActionClear;
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    return p;
}

static int verify(id<MTLTexture> tex, uint32_t seed) {
    // 0.4、0.65 按 UNorm8 舍入，BGRA 顺序；40 + 1 触发红色对照。
    const uint8_t green[] = {102, 166, 0, 255}, red[] = {0, 0, 255, 255};
    const uint8_t *expected = seed == 41 ? green : red;
    uint8_t bytes[Height * Width][4];
    [tex getBytes:bytes bytesPerRow:Width * 4 fromRegion:MTLRegionMake2D(0, 0, Width, Height) mipmapLevel:0];
    for (int i = 0; i < Width * Height; ++i) {
        if (memcmp(bytes[i], expected, 4)) {
            fprintf(stderr, "输入 %u，像素 %d 的 BGRA 为 %u %u %u %u\n", seed, i,
                    bytes[i][0], bytes[i][1], bytes[i][2], bytes[i][3]);
            return 1;
        }
    }
    return 0;
}

static int run(id<MTLCommandQueue> q, id<MTLComputePipelineState> compute,
               id<MTLRenderPipelineState> probe, id<MTLRenderPipelineState> present, uint32_t seed) {
    id<MTLDevice> dev = q.device;
    MTLHeapDescriptor *hd = [MTLHeapDescriptor new];
    hd.size = 65536;
    hd.storageMode = MTLStorageModeShared;
    hd.hazardTrackingMode = MTLHazardTrackingModeTracked;
    id<MTLHeap> heap = [dev newHeapWithDescriptor:hd];
    id<MTLBuffer> dst = [heap newBufferWithLength:4 options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeTracked];
    id<MTLBuffer> src = [dev newBufferWithBytes:&seed length:4 options:MTLResourceStorageModeShared];
    CHECK(src.gpuAddress && dst.gpuAddress && dst.contents);
    *(uint32_t *)dst.contents = 0;
    uint64_t addresses[] = {src.gpuAddress, dst.gpuAddress};
    id<MTLBuffer> args = [dev newBufferWithBytes:addresses length:sizeof addresses options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> cb = [q commandBufferWithUnretainedReferences];
    id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
    CHECK(args && ce && s2a_m3_declare(cb, ce, nil, 0, @[src, args], @[dst]));
    [ce setComputePipelineState:compute];
    [ce setBuffer:args offset:0 atIndex:0];
    [ce dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
    [ce endEncoding];

    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                width:Width height:Height mipmapped:NO];
    td.storageMode = MTLStorageModeShared;
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    id<MTLTexture> a = [dev newTextureWithDescriptor:td], b = [dev newTextureWithDescriptor:td];
    CHECK(a && b);
    id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:pass(a)];
    CHECK(re && s2a_m3_declare(cb, nil, re, MTLRenderStageFragment, @[args, dst], nil));
    [re setRenderPipelineState:probe];
    [re setFragmentBuffer:args offset:0 atIndex:0];
    [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [re endEncoding];

    NvLegacyRegistry *reg = [NvLegacyRegistry new];
    res_op ops[] = {{(__bridge void *)a, 1}, {(__bridge void *)b, 1}};
    nv_legacy_apply(reg, ops, 2);
    id<MTLSamplerState> sampler = [dev newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
    CHECK(sampler && !nv_legacy_present_begin(reg, q, cb, pass(a), nil, a, present, sampler));
    re = nv_legacy_present_begin(reg, q, cb, pass(b), nil, a, present, sampler);
    CHECK(re);
    [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [re endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.error) NSLog(@"执行失败：%@", cb.error);
    CHECK(cb.status == MTLCommandBufferStatusCompleted && *(uint32_t *)dst.contents == seed + 1);
    CHECK(!verify(a, seed) && !verify(b, seed));
    printf("%u → %u，%s，采样前后各 %d 像素一致\n", seed, seed + 1, seed == 41 ? "绿色" : "红色对照", Width * Height);
    return 0;
}

int main(int argc, char **argv) {
    alarm(30);
    @autoreleasepool {
        CHECK(argc == 3);
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        CHECK(dev && dev.argumentBuffersSupport == MTLArgumentBuffersTier2);
        id<MTLLibrary> probe = load(dev, @(argv[1])), present = nil;
        CHECK(probe);
        NSString *dir = @(argv[2]);
        NSMutableSet *found = [NSMutableSet set];
        NSArray *names = @[@"clear", @"dt", @"idx", @"present", @"restride", @"smaa_blend", @"smaa_edge", @"smaa_neighbour", @"tess", @"tex"];
        for (NSString *file in [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:nil]) {
            if (![file hasPrefix:@"gal_helper_"] || ![file.pathExtension isEqualToString:@"metallib"]) continue;
            NSString *name = [[file substringFromIndex:@"gal_helper_".length] componentsSeparatedByString:@"."].firstObject;
            if (![names containsObject:name]) continue;
            CHECK(![found containsObject:name]);
            id<MTLLibrary> lib = load(dev, [dir stringByAppendingPathComponent:file]);
            CHECK(lib.functionNames.count);
            [found addObject:name];
            if ([name isEqualToString:@"present"]) present = lib;
        }
        CHECK(found.count == names.count && present);
        printf("%s，Probe 和 %lu 个辅助库可加载\n", dev.name.UTF8String, (unsigned long)found.count);
        id<MTLFunction> inc = [probe newFunctionWithName:@"inc"];
        CHECK(inc);
        NSError *error = nil;
        id<MTLComputePipelineState> compute = [dev newComputePipelineStateWithFunction:inc error:&error];
        if (!compute) NSLog(@"计算管线失败：%@", error);
        id<MTLRenderPipelineState> first = pipeline(dev, probe, @"vert", @"frag");
        id<MTLRenderPipelineState> second = pipeline(dev, present, @"pr_vs", @"pr_fs");
        id<MTLCommandQueue> q = [dev newCommandQueue];
        CHECK(q && compute && first && second);
        for (uint32_t i = 0; i < 4; ++i) @autoreleasepool {
            CHECK(!run(q, compute, first, second, 41 - (i & 1)));
        }
    }
    return 0;
}
