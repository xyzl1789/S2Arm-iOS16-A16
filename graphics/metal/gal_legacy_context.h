// SPDX-License-Identifier: Apache-2.0
#pragma once
#import <Metal/Metal.h>

// iOS 16/17 没有驻留集。直接绑定的资源由普通命令缓冲持有至完成。
// 登记表只维护所有权和预算，不能代替间接访问所需的逐编码器 useResource。
typedef struct {
    id<MTLCommandQueue> mainQueue, readbackQueue;
    id<MTLSharedEvent> mainEvent, readbackEvent;
    NSHashTable<id<MTLResource>> *resources;
    uint64_t bytes;
} GalLegacyContext;

// 全部成功才交给调用方。只用于首次初始化，后续会话复用同一组设备对象。
static inline BOOL gal_legacy_init(GalLegacyContext *out, id<MTLDevice> device) {
    if (!out || out->resources || !device || device.argumentBuffersSupport != MTLArgumentBuffersTier2) return NO;
    GalLegacyContext ctx = {0};
    ctx.mainQueue = [device newCommandQueue];
    ctx.readbackQueue = [device newCommandQueue];
    ctx.mainEvent = [device newSharedEvent];
    ctx.readbackEvent = [device newSharedEvent];
    ctx.resources = [NSHashTable hashTableWithOptions:NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality];
    if (!ctx.mainQueue || !ctx.readbackQueue || ctx.mainQueue == ctx.readbackQueue ||
        !ctx.mainEvent || !ctx.readbackEvent || ctx.mainEvent == ctx.readbackEvent || !ctx.resources) return NO;
    *out = ctx;
    return YES;
}

// GAL 登记的是独立缓冲和纹理。重复登记同一对象不重复计费，撤销也只需一次。
static inline BOOL gal_legacy_add(GalLegacyContext *ctx, id<MTLResource> resource) {
    if (!ctx->resources || !resource || resource.device != ctx->mainQueue.device) return NO;
    @synchronized (ctx->resources) {
        if (![ctx->resources containsObject:resource]) {
            [ctx->resources addObject:resource];
            ctx->bytes += resource.allocatedSize;
        }
    }
    return YES;
}

static inline void gal_legacy_remove(GalLegacyContext *ctx, id<MTLResource> resource) {
    @synchronized (ctx->resources) {
        if (resource && [ctx->resources containsObject:resource]) {
            ctx->bytes -= resource.allocatedSize;
            [ctx->resources removeObject:resource];
        }
    }
}

static inline uint64_t gal_legacy_bytes(GalLegacyContext *ctx) {
    @synchronized (ctx->resources) { return ctx->bytes; }
}

static inline id<MTLCommandBuffer> gal_m3_command_buffer(id<MTLCommandQueue> queue, BOOL legacy) {
    return legacy ? [queue commandBuffer] : [queue commandBufferWithUnretainedReferences];
}
