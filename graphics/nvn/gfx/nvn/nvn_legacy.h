// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#pragma once
#import "../../../metal/legacy_resources.h"
#import <QuartzCore/CAMetalLayer.h>

// 由 nvn_mtl.m 或独立测试单独包含。沿用 res_q_put 的强引用和 res_commit 的提交顺序。
typedef struct { void *o; int add; } res_op;
typedef enum { NVLegacyCompute, NVLegacyBlit } NvLegacyEncoder;

@interface NvLegacyRegistry : NSObject {
@public
    NSHashTable *live;
    NSMapTable *busy;
}
@end

@implementation NvLegacyRegistry
- (instancetype)init {
    if ((self = [super init])) {
        live = [NSHashTable hashTableWithOptions:NSPointerFunctionsObjectPointerPersonality];
        // 命令缓冲经回调持有对象，登记表不反持命令缓冲。未提交就丢弃也不留下强引用环。
        busy = [NSMapTable mapTableWithKeyOptions:NSPointerFunctionsWeakMemory | NSPointerFunctionsObjectPointerPersonality
                                     valueOptions:NSPointerFunctionsWeakMemory];
    }
    return self;
}
@end

static inline void nv_legacy_apply(NvLegacyRegistry *reg, const res_op *ops, size_t n) {
    @synchronized (reg) {
        for (size_t i = 0; i < n; ++i) {
            id object = (__bridge id)ops[i].o;
            if (ops[i].add) [reg->live addObject:object];
            else [reg->live removeObject:object];
        }
    }
}

// 只比较原始指针，不对可能已从池中移走的对象发消息。命中地址表后用强引用直到声明完成。
static inline BOOL nv_legacy_word(id<MTLBuffer> buffer, const void *expected, uint64_t address, NSUInteger offset) {
    return buffer && (__bridge const void *)buffer == expected && !(address & 3) &&
           address >= buffer.gpuAddress && address - buffer.gpuAddress == offset &&
           offset <= buffer.length && buffer.length - offset >= sizeof(uint32_t);
}

static inline BOOL nv_legacy_idle(NvLegacyRegistry *reg, id object) {
    if (!reg || !object) return NO;
    @synchronized (reg) { return ![reg->busy objectForKey:object]; }
}

// 出图线程独占等待值。编码失败或没提交时保留它，下一张命令缓冲仍需等待。
static inline BOOL nv_legacy_present_wait(id<MTLCommandBuffer> cb, id<MTLSharedEvent> event, uint64_t value) {
    if (!cb || cb.status != MTLCommandBufferStatusNotEnqueued) return NO;
    if (!value) return YES;
    // 跨设备共享事件的 device 按 MTLEvent 约定可为空，A16 上本机创建也返回 nil。
    if (!event || (event.device && event.device != cb.device)) return NO;
    [cb encodeWaitForEvent:event value:value];
    return YES;
}
static inline void nv_legacy_present_submitted(id<MTLCommandBuffer> cb, uint64_t *pending) {
    if (cb && cb.status >= MTLCommandBufferStatusCommitted) *pending = 0;
}

// 普通二维彩色纹理，按实际拷贝区域校验最后一行。局部更新的源偏移可能已包含行列偏移。
static inline BOOL nv_legacy_upload(NvLegacyRegistry *reg, id<MTLCommandQueue> queue, id<MTLCommandBuffer> cb,
                                    id<MTLBlitCommandEncoder> blit, id<MTLBuffer> src, NSUInteger off,
                                    NSUInteger row, NSUInteger image, MTLSize size, id<MTLTexture> dst,
                                    NSUInteger slice, NSUInteger level, MTLOrigin origin) {
    if (!reg || !queue || !cb || cb.commandQueue != queue || cb.status != MTLCommandBufferStatusNotEnqueued ||
        ![blit conformsToProtocol:@protocol(MTLBlitCommandEncoder)] || blit.device != queue.device ||
        src.device != queue.device || dst.device != queue.device || src.heap || dst.heap || src.isAliasable ||
        dst.isAliasable || dst.parentTexture || dst.buffer || dst.iosurface || dst.isSparse || dst.framebufferOnly ||
        src.hazardTrackingMode == MTLHazardTrackingModeUntracked || dst.hazardTrackingMode == MTLHazardTrackingModeUntracked ||
        dst.storageMode == MTLStorageModeMemoryless || dst.textureType != MTLTextureType2D || slice ||
        level >= dst.mipmapLevelCount || level >= sizeof(NSUInteger)*8 || origin.z || size.depth != 1 ||
        !size.width || !size.height || !row || !image) return NO;
    NSUInteger unit;
    switch (dst.pixelFormat) {
        case MTLPixelFormatRGBA8Unorm: case MTLPixelFormatRGBA8Unorm_sRGB:
        case MTLPixelFormatBGRA8Unorm: case MTLPixelFormatBGRA8Unorm_sRGB: unit = 4; break;
        case MTLPixelFormatRG8Unorm: unit = 2; break;
        case MTLPixelFormatR8Unorm: unit = 1; break;
        default: return NO;
    }
    NSUInteger width = MAX(dst.width >> level, 1u), height = MAX(dst.height >> level, 1u);
    if (origin.x >= width || origin.y >= height || size.width > width-origin.x || size.height > height-origin.y ||
        off % unit || row % unit || image % unit || size.width > row/unit || size.height > image/row ||
        row > 32767 * unit || off > src.length || size.width * unit > src.length-off ||
        size.height-1 > (src.length-off-size.width*unit)/row) return NO;
    @synchronized (reg) {
        if (![reg->live containsObject:src] || ![reg->live containsObject:dst]) return NO;
        id reader = [reg->busy objectForKey:src], writer = [reg->busy objectForKey:dst];
        if ((reader && reader != cb) || (writer && writer != cb)) return NO;
        [reg->busy setObject:cb forKey:src];
        [reg->busy setObject:cb forKey:dst];
    }
    [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
        @synchronized (reg) {
            if ([reg->busy objectForKey:src] == done) [reg->busy removeObjectForKey:src];
            if ([reg->busy objectForKey:dst] == done) [reg->busy removeObjectForKey:dst];
        }
    }];
    [blit copyFromBuffer:src sourceOffset:off sourceBytesPerRow:row sourceBytesPerImage:image sourceSize:size
               toTexture:dst destinationSlice:slice destinationLevel:level destinationOrigin:origin];
    return YES;
}

// 仅用于连续的直接片元采样槽、一个颜色附件的直接绘制。由调用方传入刚取得的画布纹理，
// 离屏目标则必须显式登记。先占用整条视图链再开编码器，避免拒绝时触发附件清除。
static inline id<MTLRenderCommandEncoder> nv_legacy_textures_begin(
    NvLegacyRegistry *reg, id<MTLCommandQueue> queue, id<MTLCommandBuffer> cb,
    MTLRenderPassDescriptor *pass, id<CAMetalDrawable> drawable, NSArray<id<MTLTexture>> *sources,
    id<MTLRenderPipelineState> pipeline, NSArray<id<MTLSamplerState>> *samplers) {
    sources = [sources copy]; samplers = [samplers copy];
    if (!sources.count || sources.count > 16 || samplers.count != sources.count) return nil;
    id<MTLTexture> dst = pass.colorAttachments[0].texture;
    id<MTLTexture> drawableTarget = drawable.texture;
    if (drawable && !drawableTarget) return nil;
    if (!reg || !queue || cb.commandQueue != queue || cb.status != MTLCommandBufferStatusNotEnqueued ||
        pipeline.device != queue.device ||
        dst.device != queue.device || (drawableTarget && dst != drawableTarget) ||
        dst.textureType != MTLTextureType2D || !(dst.usage & MTLTextureUsageRenderTarget) ||
        dst.parentTexture || dst.buffer || dst.heap || dst.isAliasable || dst.isSparse ||
        dst.storageMode == MTLStorageModeMemoryless || dst.hazardTrackingMode == MTLHazardTrackingModeUntracked ||
        (!drawableTarget && dst.iosurface) || pass.depthAttachment.texture || pass.stencilAttachment.texture ||
        pass.colorAttachments[0].resolveTexture || pass.colorAttachments[0].storeAction != MTLStoreActionStore) return nil;
    for (NSUInteger i = 1; i < 8; ++i) if (pass.colorAttachments[i].texture) return nil;
    NSHashTable *keys = [NSHashTable hashTableWithOptions:NSPointerFunctionsObjectPointerPersonality];
    [keys addObject:dst];
    NSMutableArray *roots = [NSMutableArray arrayWithCapacity:sources.count];
    for (NSUInteger i = 0; i < sources.count; i++) {
        id<MTLTexture> root = sources[i];
        if (samplers[i].device != queue.device || root.textureType != MTLTextureType2D || root.framebufferOnly ||
            !(root.usage & MTLTextureUsageShaderRead)) return nil;
        // 多个采样槽允许引用同一张图或同一父图的不同视图，不能回读当前颜色附件。
        for (;;) {
            if (root == dst || root.device != queue.device || root.heap || root.buffer || root.iosurface ||
                root.isAliasable || root.isSparse || root.storageMode == MTLStorageModeMemoryless ||
                root.hazardTrackingMode == MTLHazardTrackingModeUntracked) return nil;
            [keys addObject:root];
            if (!root.parentTexture) break;
            root = root.parentTexture;
        }
        [roots addObject:root];
    }
    id<MTLRenderCommandEncoder> encoder;
    @synchronized (reg) {
        if (!drawableTarget && ![reg->live containsObject:dst]) return nil;
        for (id root in roots) if (![reg->live containsObject:root]) return nil;
        for (id key in keys) {
            id owner = [reg->busy objectForKey:key];
            if (owner && owner != cb) return nil;
        }
        encoder = [cb renderCommandEncoderWithDescriptor:pass];
        if (!encoder) return nil;
        for (id key in keys) [reg->busy setObject:cb forKey:key];
    }
    // 附件由渲染遍声明，不能把仅供帧缓冲的画布当作着色器写入资源。
    [encoder setRenderPipelineState:pipeline];
    for (NSUInteger i = 0; i < sources.count; i++) {
        [encoder useResource:sources[i] usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
        [encoder setFragmentTexture:sources[i] atIndex:i];
        [encoder setFragmentSamplerState:samplers[i] atIndex:i];
    }
    [cb addCompletedHandler:^(id<MTLCommandBuffer> finished) {
        (void)pipeline.device;
        (void)samplers.count;
        @synchronized (reg) {
            for (id key in keys) {
                if ([reg->busy objectForKey:key] == finished) [reg->busy removeObjectForKey:key];
            }
        }
    }];
    return encoder;
}

static inline id<MTLRenderCommandEncoder> nv_legacy_present_begin(
    NvLegacyRegistry *reg, id<MTLCommandQueue> queue, id<MTLCommandBuffer> cb,
    MTLRenderPassDescriptor *pass, id<CAMetalDrawable> drawable, id<MTLTexture> src,
    id<MTLRenderPipelineState> pipeline, id<MTLSamplerState> sampler) {
    if (!src || !sampler) return nil;
    return nv_legacy_textures_begin(reg, queue, cb, pass, drawable, @[src], pipeline, @[sampler]);
}

// 仅收完整列出的普通缓冲和带跟踪的自动堆缓冲。调用方须在对应 cb 上创建 encoder，
// 不得同时改写这块内存、另建重叠的零拷贝映射或调用 makeAliasable。
// 拷贝直接绑定，没有 useResource 接口。计算在 dispatch 前逐个声明间接访问。
static inline BOOL nv_legacy_use(NvLegacyRegistry *reg, id<MTLCommandQueue> queue, id<MTLCommandBuffer> cb,
                                 id<MTLCommandEncoder> encoder, NvLegacyEncoder kind,
                                 NSArray<id<MTLResource>> *reads, NSArray<id<MTLResource>> *writes) {
    if (!reg || !queue || cb.commandQueue != queue || cb.status != MTLCommandBufferStatusNotEnqueued ||
        encoder.device != queue.device || !reads || !writes.count) return NO;
    if (kind == NVLegacyCompute) {
        if (!reads.count || ![encoder conformsToProtocol:@protocol(MTLComputeCommandEncoder)]) return NO;
    } else if (kind != NVLegacyBlit || ![encoder conformsToProtocol:@protocol(MTLBlitCommandEncoder)]) return NO;

    NSHashTable *objects = [NSHashTable hashTableWithOptions:NSPointerFunctionsObjectPointerPersonality];
    for (id<MTLResource> r in [reads arrayByAddingObjectsFromArray:writes]) {
        if (![r conformsToProtocol:@protocol(MTLBuffer)] || r.device != queue.device || r.isAliasable ||
            r.storageMode == MTLStorageModeMemoryless || r.hazardTrackingMode == MTLHazardTrackingModeUntracked) return NO;
        id<MTLHeap> heap = r.heap;
        if (heap) {
            if (heap.type != MTLHeapTypeAutomatic || heap.hazardTrackingMode != MTLHazardTrackingModeTracked) return NO;
            [objects addObject:heap];
        }
        [objects addObject:r];
    }
    @synchronized (reg) {
        // 按实际命令缓冲隔离。另一缓冲即使同队列也可能尚未提交，不能据此推断有序。
        // 普通自动堆来自已登记的缓冲，不会另走 res_add。只要求对象本身在表中，
        // 仍将所属堆作为独立的在途冲突键，持有到完成。单独登记堆不能授权未登记的缓冲。
        for (id resource in reads) if (![reg->live containsObject:resource]) return NO;
        for (id resource in writes) if (![reg->live containsObject:resource]) return NO;
        for (id key in objects) {
            id owner = [reg->busy objectForKey:key];
            if (owner && owner != cb) return NO;
        }
        if (kind == NVLegacyCompute && !s2a_m3_declare(cb, (id<MTLComputeCommandEncoder>)encoder,
                                                      nil, 0, reads, writes)) return NO;
        for (id key in objects) [reg->busy setObject:cb forKey:key];
    }
    [cb addCompletedHandler:^(id<MTLCommandBuffer> finished) {
        @synchronized (reg) {
            for (id key in objects) {
                if ([reg->busy objectForKey:key] == finished) [reg->busy removeObjectForKey:key];
            }
        }
    }];
    return YES;
}
