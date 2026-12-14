// SPDX-License-Identifier: Apache-2.0
#pragma once
#import "legacy_resources.h"

// SDR 出图。两遍共用同一命令缓冲，或用 s2a_gal16_submit 按完成顺序跨队列交接。
// 输入和中间纹理由调用者独占到完成。
// 参数顺序与 gal_present.m 中的 CP 一致。使用 setFragmentBytes 复制常量。
typedef struct {
    int32_t origin[2], size[2], flip[2], maxCoord[2];
} S2AGalCapture16;

typedef struct {
    id<MTLRenderPipelineState> capture, present;
    id<MTLSamplerState> sampler;
} S2AGalPresent16;

static inline BOOL s2a_gal16_prepare(S2AGalPresent16 *states, id<MTLLibrary> lib, NSError **error) {
    id<MTLDevice> dev = lib.device;
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    pd.vertexFunction = [lib newFunctionWithName:@"pr_vs"];
    pd.fragmentFunction = [lib newFunctionWithName:@"cap_fs"];
    if (!pd.vertexFunction || !pd.fragmentFunction) return NO;
    states->capture = [dev newRenderPipelineStateWithDescriptor:pd error:error];
    if (!states->capture) return NO;
    pd.fragmentFunction = [lib newFunctionWithName:@"pr_fs"];
    if (!pd.fragmentFunction) return NO;
    states->present = [dev newRenderPipelineStateWithDescriptor:pd error:error];
    MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterNearest;
    sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    states->sampler = [dev newSamplerStateWithDescriptor:sd];
    return states->present && states->sampler;
}

static inline id<MTLTexture> s2a_gal16_frame(id<MTLDevice> dev, NSUInteger width, NSUInteger height) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                width:width height:height mipmapped:NO];
    td.storageMode = MTLStorageModeShared;
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    return [dev newTextureWithDescriptor:td];
}

// 仅支持独立、带跟踪的二维纹理。最终目标可为只允许帧缓冲访问的画布。
static inline BOOL s2a_gal16_encode(id<MTLCommandBuffer> capture, id<MTLCommandBuffer> screen,
                                    const S2AGalPresent16 *states, id<MTLTexture> input, id<MTLTexture> frame,
                                    id<MTLTexture> output, int32_t x, int32_t y, BOOL flipX, BOOL flipY) {
    if (!capture || !screen || !states || capture.device != screen.device ||
        capture.status != MTLCommandBufferStatusNotEnqueued || screen.status != MTLCommandBufferStatusNotEnqueued ||
        !input || !frame || !output || input == frame || frame == output || input == output ||
        states->capture.device != capture.device || states->present.device != capture.device ||
        states->sampler.device != capture.device) return NO;
    for (id<MTLTexture> t in @[input, frame, output]) {
        if (t.device != capture.device || t.textureType != MTLTextureType2D || t.pixelFormat != MTLPixelFormatBGRA8Unorm ||
            t.parentTexture || t.buffer || t.heap || t.isAliasable || t.isSparse || t.storageMode == MTLStorageModeMemoryless ||
            t.hazardTrackingMode == MTLHazardTrackingModeUntracked) return NO;
        if (t != output && (t.framebufferOnly || t.iosurface || !(t.usage & MTLTextureUsageShaderRead))) return NO;
        if (t != input && !(t.usage & MTLTextureUsageRenderTarget)) return NO;
    }
    S2AGalCapture16 params = {{x, y}, {(int32_t)frame.width, (int32_t)frame.height},
                              {!!flipX, !!flipY}, {(int32_t)input.width - 1, (int32_t)input.height - 1}};
    if (x > INT32_MAX - params.size[0] + 1 || y > INT32_MAX - params.size[1] + 1) return NO;
    for (int i = 0; i < 2; ++i) {
        id<MTLCommandBuffer> cb = i ? screen : capture;
        id<MTLTexture> src = i ? frame : input, dst = i ? output : frame;
        id<MTLRenderPipelineState> pso = i ? states->present : states->capture;
        id<MTLSamplerState> sampler = states->sampler;
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = dst;
        pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
        if (!enc || !s2a_m3_declare(cb, nil, enc, MTLRenderStageFragment, @[src], nil)) {
            [enc endEncoding];
            return NO;
        }
        [enc setRenderPipelineState:pso];
        [enc setFragmentTexture:src atIndex:0];
        if (i) [enc setFragmentSamplerState:sampler atIndex:0];
        else [enc setFragmentBytes:&params length:sizeof params atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        // 颜色附件由渲染遍声明。无保留引用的命令缓冲仍需延长对象寿命。
        [cb addCompletedHandler:^(id<MTLCommandBuffer> finished) {
            (void)finished; (void)pso; (void)dst; (void)sampler;
        }];
    }
    return YES;
}

// 仅用于后台检查线程。先等定格成功再提交显示，避免渲染通道内跨队列互等。
static inline BOOL s2a_gal16_submit(id<MTLCommandBuffer> capture, id<MTLCommandBuffer> screen) {
    if (!capture || !screen || capture.device != screen.device ||
        capture.status != MTLCommandBufferStatusNotEnqueued || screen.status != MTLCommandBufferStatusNotEnqueued) return NO;
    [capture commit];
    [capture waitUntilCompleted];
    if (capture.status != MTLCommandBufferStatusCompleted) return NO;
    if (capture == screen) return YES;
    [screen commit];
    [screen waitUntilCompleted];
    return screen.status == MTLCommandBufferStatusCompleted;
}
