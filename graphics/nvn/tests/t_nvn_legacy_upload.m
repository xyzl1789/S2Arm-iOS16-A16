// SPDX-License-Identifier: Apache-2.0
// 独立编译本文件，只用合成像素；在 A16 真机验证 Metal 3 上传、双采样与读回。
#import "../gfx/nvn/nvn_legacy.h"
#include <stdio.h>
#include <unistd.h>
#define CHECK(...) do { if (!(__VA_ARGS__)) { fprintf(stderr, "检查失败，行 %d：%s\n", __LINE__, #__VA_ARGS__); fflush(stderr); _exit(1); } } while (0)

static void change(NvLegacyRegistry *reg, id object, int add) {
    res_op op = {(__bridge void *)object, add};
    nv_legacy_apply(reg, &op, 1);
}

static MTLRenderPassDescriptor *pass(id<MTLTexture> dst) {
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = dst;
    p.colorAttachments[0].loadAction = MTLLoadActionClear;
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    return p;
}

int main(void) {
    alarm(20);
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> q = [dev newCommandQueue], aux = [dev newCommandQueue];
        CHECK(dev && q && aux && q != aux);
        MTLCompileOptions *opts = [MTLCompileOptions new]; opts.languageVersion = MTLLanguageVersion3_0;
        NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
            @"struct V { float4 p [[position]]; float2 uv; };\n"
            @"vertex V vs(uint i [[vertex_id]]) { float2 p=float2((i<<1)&2,i&2); V v; v.p=float4(p*2-1,0,1); v.uv=float2(p.x,1-p.y); return v; }\n"
            @"fragment float4 fs(V v [[stage_in]], texture2d<float> a [[texture(0)]], texture2d<float> b [[texture(1)]], sampler sa [[sampler(0)]], sampler sb [[sampler(1)]]) { return float4(a.sample(sa,v.uv).r,b.sample(sb,v.uv).g,a.sample(sa,v.uv).b,b.sample(sb,v.uv).a); }";
        NSError *error = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:source options:opts error:&error];
        if (!lib) NSLog(@"MSL 编译失败：%@", error);
        CHECK(lib);
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vs"];
        pd.fragmentFunction = [lib newFunctionWithName:@"fs"];
        pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
        id<MTLRenderPipelineState> pipeline = [dev newRenderPipelineStateWithDescriptor:pd error:&error];
        CHECK(pipeline);
        MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
        sd.minFilter = MTLSamplerMinMagFilterNearest;
        sd.magFilter = MTLSamplerMinMagFilterNearest;
        sd.mipFilter = MTLSamplerMipFilterNearest;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        id<MTLSamplerState> sampler = [dev newSamplerStateWithDescriptor:sd];
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:2 height:2 mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> a = [dev newTextureWithDescriptor:td];
        id<MTLTexture> b = [dev newTextureWithDescriptor:td];
        td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:4 height:4 mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        id<MTLTexture> dst = [dev newTextureWithDescriptor:td];
        id<MTLBuffer> result = [dev newBufferWithLength:64 options:MTLResourceStorageModeShared];
        id<MTLSharedEvent> gate = [dev newSharedEvent];
        CHECK(sampler && a && b && dst && result && gate);
        NvLegacyRegistry *reg = [NvLegacyRegistry new];
        __weak id<MTLBuffer> weakSrc;
        __weak id<MTLTexture> weakA, weakB, weakDst;
        uint8_t expectedA[16] = {
            11,22,33,255, 44,55,66,255,
            77,88,99,255, 110,121,132,255
        };
        uint8_t expectedB[16] = {
            140,150,160,255, 170,180,190,255,
            200,210,220,255, 230,240,250,255
        };
        uint8_t bytes[32]; memcpy(bytes, expectedA, 16); memcpy(bytes + 16, expectedB, 16);
        @autoreleasepool {
            id<MTLBuffer> src = [dev newBufferWithBytes:bytes length:sizeof bytes options:MTLResourceStorageModeShared];
            CHECK(src);
            weakSrc = src; weakA = a; weakB = b; weakDst = dst;
            change(reg, src, 1); change(reg, a, 1); change(reg, b, 1); change(reg, dst, 1);
            id<MTLCommandBuffer> cb = [q commandBufferWithUnretainedReferences];
            CHECK(cb && !cb.retainedReferences);
            [cb encodeWaitForEvent:gate value:1];
            id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
            CHECK(blit);
            CHECK(!nv_legacy_upload(reg, q, cb, blit, src, 17, 8, 16, MTLSizeMake(2,2,1), a, 0, 0, MTLOriginMake(0,0,0)));
            CHECK(!nv_legacy_upload(reg, q, cb, blit, src, 0, 4, 8, MTLSizeMake(2,2,1), a, 0, 0, MTLOriginMake(0,0,0)));
            CHECK(!nv_legacy_upload(reg, q, cb, blit, src, 0, 8, 8, MTLSizeMake(2,2,1), a, 0, 0, MTLOriginMake(0,0,0)));
            CHECK(!nv_legacy_upload(reg, q, cb, blit, src, 0, 8, 16, MTLSizeMake(2,2,1), a, 0, 0, MTLOriginMake(3,0,0)));
            CHECK(!nv_legacy_upload(reg, q, cb, blit, src, 0, 8, 16, MTLSizeMake(2,2,1), nil, 0, 0, MTLOriginMake(0,0,0)));
            CHECK(nv_legacy_upload(reg, q, cb, blit, src, 0, 8, 16, MTLSizeMake(2,2,1), a, 0, 0, MTLOriginMake(0,0,0)));
            CHECK(nv_legacy_upload(reg, q, cb, blit, src, 16, 8, 16, MTLSizeMake(2,2,1), b, 0, 0, MTLOriginMake(0,0,0)));
            id<MTLCommandBuffer> other = [aux commandBuffer];
            id<MTLBlitCommandEncoder> otherBlit = [other blitCommandEncoder];
            CHECK(other && otherBlit);
            CHECK(!nv_legacy_upload(reg, aux, other, otherBlit, src, 0, 8, 16, MTLSizeMake(2,2,1), a, 0, 0, MTLOriginMake(0,0,0)));
            CHECK(!nv_legacy_readback(reg, aux, other, otherBlit, a, result));
            CHECK(!nv_legacy_texture_copy(reg, aux, other, otherBlit, a, 0, 0, MTLOriginMake(0,0,0),
                                          MTLSizeMake(2,2,1), b, 0, 0, MTLOriginMake(0,0,0)));
            [otherBlit endEncoding];
            [blit endEncoding];
            CHECK(!nv_legacy_textures_begin(reg, aux, other, pass(dst), nil, @[a,b], pipeline, @[sampler,sampler]));
            id<MTLTexture> unregistered = [dev newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:2 height:2 mipmapped:NO]];
            CHECK(unregistered && !nv_legacy_textures_begin(reg, q, cb, pass(dst), nil, @[a,unregistered], pipeline, @[sampler,sampler]));
            MTLRenderPassDescriptor *rp = pass(dst);
            CHECK(!nv_legacy_textures_begin(reg, q, cb, rp, nil, @[a, dst], pipeline, @[sampler, sampler]));
            id<MTLRenderCommandEncoder> render = nv_legacy_textures_begin(reg, q, cb, rp, nil, @[a,b], pipeline, @[sampler,sampler]);
            CHECK(render);
            [render setViewport:(MTLViewport){0,0,4,4,0,1}];
            [render drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [render endEncoding];
            id<MTLBlitCommandEncoder> readback = [cb blitCommandEncoder];
            CHECK(readback);
            [readback copyFromTexture:dst sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                           sourceSize:MTLSizeMake(4,4,1) toBuffer:result destinationOffset:0 destinationBytesPerRow:16 destinationBytesPerImage:64];
            [readback endEncoding];
            change(reg, src, 0); change(reg, a, 0); change(reg, b, 0); change(reg, dst, 0);
            CHECK(weakSrc && weakA && weakB && weakDst);
            CHECK(!nv_legacy_idle(reg, src) && !nv_legacy_idle(reg, a) && !nv_legacy_idle(reg, b));
            a = nil; b = nil; dst = nil;
            gate.signaledValue = 1;
            [cb commit];
            [cb waitUntilCompleted];
            CHECK(cb.status == MTLCommandBufferStatusCompleted);
            CHECK(nv_legacy_idle(reg, src) && nv_legacy_idle(reg, weakA) && nv_legacy_idle(reg, weakB) && nv_legacy_idle(reg, weakDst));
            cb = nil;
        }
        BOOL released = NO;
        for (int i = 0; i < 100 && !released; i++) {
            @autoreleasepool { released = !weakSrc && !weakA && !weakB && !weakDst; }
            if (!released) usleep(1000);
        }
        CHECK(released);
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            unsigned k = (unsigned)(y / 2) * 2 + (unsigned)(x / 2);
            const uint8_t want[4] = {expectedA[4*k], expectedB[4*k+1], expectedA[4*k+2], expectedB[4*k+3]};
            const uint8_t *got = (const uint8_t *)result.contents + 4*(4*y+x);
            if (memcmp(got, want, sizeof want)) {
                fprintf(stderr, "像素不符 (%d,%d)：实际 %u,%u,%u,%u，预期 %u,%u,%u,%u\n", x, y, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]); fflush(stderr); _exit(1);
            }
        }
        printf("%s：上传两张合成二维纹理后同时采样，16 像素共 64 字节逐字节正确；源/目标在途冲突、登记、范围拒绝、完成释放通过\n", dev.name.UTF8String);
    }
    return 0;
}
