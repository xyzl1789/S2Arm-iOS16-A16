// SPDX-License-Identifier: Apache-2.0
#import <UIKit/UIKit.h>
#import "../../graphics/nvn/host/display_compat.h"
#import "../../graphics/metal/msl_compat.h"
#import "../../graphics/metal/legacy_resources.h"

// 只用自有的 32 位整数与测试着色器。通过间接指针跨编码器传递 41 → 42，
// 再由片元阶段从堆缓冲中读回。单队列，启用自动危险跟踪，不复用在途内存。
NSString *s2a_compat_probe(CAMetalLayer *layer) {
    id<MTLDevice> dev = layer.device;
    if (!dev || dev.argumentBuffersSupport != MTLArgumentBuffersTier2) return @"设备不支持二级参数缓冲";
    NSString *src = @"#include <metal_stdlib>\nusing namespace metal;\n"
        @"struct Args { device const uint *src; device uint *dst; };\n"
        @"kernel void inc(device const Args &a [[buffer(0)]]) { *a.dst = *a.src + 1u; }\n"
        @"vertex float4 vert(uint i [[vertex_id]]) { float2 p[] = {float2(-1,-1),float2(3,-1),float2(-1,3)}; return float4(p[i],0,1); }\n"
        @"fragment float4 frag(device const Args &a [[buffer(0)]]) { return *a.dst == 42u ? float4(0,0.65,0.4,1) : float4(1,0,0,1); }";
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:src options:s2a_msl_options(NO) error:&err];
    if (!lib) return err.localizedDescription ?: @"着色器编译失败";
    id<MTLComputePipelineState> compute = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"inc"] error:&err];
    if (!compute) return err.localizedDescription ?: @"计算管线不可用";
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"vert"];
    pd.fragmentFunction = [lib newFunctionWithName:@"frag"];
    pd.colorAttachments[0].pixelFormat = layer.pixelFormat;
    id<MTLRenderPipelineState> render = [dev newRenderPipelineStateWithDescriptor:pd error:&err];
    if (!render) return err.localizedDescription ?: @"渲染管线不可用";

    MTLHeapDescriptor *hd = [MTLHeapDescriptor new];
    hd.storageMode = MTLStorageModeShared;
    hd.hazardTrackingMode = MTLHazardTrackingModeTracked;
    hd.size = 65536;
    id<MTLHeap> heap = [dev newHeapWithDescriptor:hd];
    id<MTLBuffer> dst = [heap newBufferWithLength:sizeof(uint32_t) options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeTracked];
    uint32_t value = 41;
    id<MTLBuffer> input = [dev newBufferWithBytes:&value length:sizeof(value) options:MTLResourceStorageModeShared];
    if (!input || !dst || !dst.contents) return @"共享缓冲或堆分配失败";
    *(uint32_t *)dst.contents = 0;
    uint64_t addresses[] = {input.gpuAddress, dst.gpuAddress};
    if (!addresses[0] || !addresses[1]) return @"无法取得 GPU 地址";
    id<MTLBuffer> args = [dev newBufferWithBytes:addresses length:sizeof(addresses) options:MTLResourceStorageModeShared];
    id<MTLCommandQueue> queue = [dev newCommandQueue];
    id<MTLCommandBuffer> cb = [queue commandBufferWithUnretainedReferences];
    id<CAMetalDrawable> drawable = s2a_present_drawable(layer, nil);
    if (!args || !cb || !drawable) return @"命令缓冲或画布不可用";
    id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
    if (!ce || !s2a_m3_declare(cb, ce, nil, 0, @[input, args], @[dst])) {
        [ce endEncoding]; return @"计算资源声明失败";
    }
    [ce setComputePipelineState:compute];
    [ce setBuffer:args offset:0 atIndex:0];
    [ce dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
    [ce endEncoding];
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = drawable.texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:pass];
    if (!re || !s2a_m3_declare(cb, nil, re, MTLRenderStageFragment, @[args, dst], nil)) {
        [re endEncoding]; return @"片元资源声明失败";
    }
    [re setRenderPipelineState:render];
    [re setFragmentBuffer:args offset:0 atIndex:0];
    [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [re endEncoding];
    [cb presentDrawable:drawable];
    [cb addCompletedHandler:^(id<MTLCommandBuffer> finished) {
        (void)finished; (void)compute.label; (void)render.label; (void)drawable.texture;
    }];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted) return cb.error.localizedDescription ?: @"GPU 执行失败";
    if (*(uint32_t *)dst.contents != 42) return @"计算结果与预期 42 不符";
    return @"计算读回 42，出图应为绿色。此检查仅覆盖一组缓冲。";
}
