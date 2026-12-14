// SPDX-License-Identifier: Apache-2.0
#import "../gal_backend_select.h"
#import "../gal_legacy_context.h"
#include <stdio.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "第 %d 行失败：%s\n", __LINE__, #x); return 1; } } while (0)

// 在 iOS 16.3–17 验证 GAL 直接绑定资源的路径。两条队列独立推进，读回先等写完。
int main(void) {
    alarm(20);
    @autoreleasepool {
        int compat, legacy;
        int backend = gal_be_select(&compat, &legacy);
        CHECK(backend == GAL_BE_MTL3 && compat && legacy);
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        GalLegacyContext ctx = {0};
        CHECK(!gal_legacy_init(&ctx, nil) && !ctx.mainQueue);
        CHECK(gal_legacy_init(&ctx, dev));
        CHECK(!gal_legacy_init(&ctx, dev));
        CHECK(ctx.mainQueue != ctx.readbackQueue && ctx.mainEvent != ctx.readbackEvent);
        CHECK(!gal_legacy_add(&ctx, nil));
        CHECK(!gal_m3_command_buffer(ctx.mainQueue, NO).retainedReferences);
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:64 height:16 mipmapped:NO];
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> texture = [dev newTextureWithDescriptor:td];
        CHECK(texture && texture.allocatedSize && gal_legacy_add(&ctx, texture));
        CHECK(gal_legacy_bytes(&ctx) == texture.allocatedSize);
        for (uint64_t n = 1; n <= 32; ++n) @autoreleasepool {
            __weak id<MTLBuffer> srcRef;
            id<MTLCommandBuffer> cb = gal_m3_command_buffer(ctx.mainQueue, YES);
            CHECK(cb && cb.retainedReferences);
            @autoreleasepool {
                id<MTLBuffer> src = [dev newBufferWithLength:4096 options:MTLResourceStorageModeShared];
                CHECK(src && src.allocatedSize && gal_legacy_add(&ctx, src) && gal_legacy_add(&ctx, src));
                CHECK(gal_legacy_bytes(&ctx) == texture.allocatedSize + src.allocatedSize);
                srcRef = src;
                for (unsigned i = 0; i < 4096; ++i) ((uint8_t *)src.contents)[i] = (uint8_t)(n * 17 + i);
            }
            @autoreleasepool {
                CHECK(srcRef);
                id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
                CHECK(blit);
                [blit copyFromBuffer:srcRef sourceOffset:0 sourceBytesPerRow:256 sourceBytesPerImage:4096 sourceSize:MTLSizeMake(64,16,1)
                           toTexture:texture destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
                [blit endEncoding];
                [cb encodeSignalEvent:ctx.mainEvent value:n];
                gal_legacy_remove(&ctx, srcRef);
                gal_legacy_remove(&ctx, srcRef);
                CHECK(gal_legacy_bytes(&ctx) == texture.allocatedSize);
            }
            @autoreleasepool { CHECK(srcRef); }
            [cb commit];
            CHECK([ctx.mainEvent waitUntilSignaledValue:n timeoutMS:2000]);
            CHECK(ctx.readbackEvent.signaledValue == n - 1);
            id<MTLBuffer> dst = [dev newBufferWithLength:4096 options:MTLResourceStorageModeShared];
            id<MTLCommandBuffer> read = [ctx.readbackQueue commandBuffer];
            id<MTLBlitCommandEncoder> enc = [read blitCommandEncoder];
            CHECK(dst && enc);
            [enc copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(64,16,1)
                        toBuffer:dst destinationOffset:0 destinationBytesPerRow:256 destinationBytesPerImage:4096];
            [enc endEncoding];
            [read encodeSignalEvent:ctx.readbackEvent value:n];
            [read commit];
            CHECK([ctx.readbackEvent waitUntilSignaledValue:n timeoutMS:2000]);
            [read waitUntilCompleted]; [cb waitUntilCompleted];
            CHECK(read.status == MTLCommandBufferStatusCompleted && cb.status == MTLCommandBufferStatusCompleted);
            for (unsigned i = 0; i < 4096; ++i) CHECK(((uint8_t *)dst.contents)[i] == (uint8_t)(n * 17 + i));
        }
        gal_legacy_remove(&ctx, texture);
        CHECK(!ctx.resources.count && !gal_legacy_bytes(&ctx));
        printf("%s，后端 %d，原生 BC %d，双队列 32 轮共 131072 字节一致，登记表归零\n", dev.name.UTF8String, backend, gal_device_supports_bc(dev));
    }
    return 0;
}
