// SPDX-License-Identifier: Apache-2.0
// 直接编译本文件，不含宿主。链接 Foundation、Metal、QuartzCore，开启 ARC 和 blocks。
// 两队列先抢同一父纹理，再按完成顺序交接。画布测试不挂接屏幕。
#import "../gfx/nvn/nvn_legacy.h"
#include <stdio.h>
#include <unistd.h>
#define CHECK(...) do { if (!(__VA_ARGS__)) { fprintf(stderr, "检查失败，行 %d：%s\n", __LINE__, #__VA_ARGS__); fflush(stderr); _exit(1); } } while (0)

static void change(NvLegacyRegistry *reg, id obj, int add) {
    res_op op = {(__bridge void *)obj, add};
    nv_legacy_apply(reg, &op, 1);
}
static MTLRenderPassDescriptor *pass(id<MTLTexture> dst) {
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = dst;
    p.colorAttachments[0].loadAction = MTLLoadActionClear;
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    return p;
}
static void draw(id<MTLCommandBuffer> cb, id<MTLRenderCommandEncoder> en, id<MTLTexture> dst,
                 id<MTLBuffer> result, NSUInteger offset, BOOL flip) {
    CHECK(en);
    float uv[16] = {0,flip ? 1.f : 0.f,1,flip ? -1.f : 1.f};
    [en setViewport:(MTLViewport){0,0,4,4,0,1}];
    [en setFragmentBytes:uv length:sizeof uv atIndex:0];
    [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [en endEncoding];
    id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
    CHECK(be);
    [be copyFromTexture:dst sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(4,4,1) toBuffer:result destinationOffset:offset destinationBytesPerRow:16 destinationBytesPerImage:64];
    [be endEncoding];
}
static void run(id<MTLCommandQueue> q, id<MTLCommandQueue> aux, id<MTLRenderPipelineState> pipeline, uint8_t seed) {
    id<MTLDevice> dev = q.device;
    NvLegacyRegistry *reg = [NvLegacyRegistry new];
    id<MTLSharedEvent> gate = [dev newSharedEvent];
    id<MTLBuffer> out = [dev newBufferWithLength:128 options:MTLResourceStorageModeShared];
    CHECK(gate && out);
    uint8_t rgba[16] = {seed,10,20,255, 12,180,33,255, 50,40,225,255, 192,152,13,255};
    __weak id<MTLTexture> weakParent, weakView, weakTarget;
    @autoreleasepool {
        MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm_sRGB width:2 height:2 mipmapped:NO];
        sd.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
        sd.storageMode = MTLStorageModeShared;
        id<MTLTexture> parent = [dev newTextureWithDescriptor:sd];
        id<MTLTexture> sibling = [parent newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm];
        CHECK(parent && sibling && sibling.parentTexture == parent);
        weakParent = parent;
        [parent replaceRegion:MTLRegionMake2D(0,0,2,2) mipmapLevel:0 withBytes:rgba bytesPerRow:8];
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:4 height:4 mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> other = [dev newTextureWithDescriptor:td];
        id<MTLSamplerState> sampler = [dev newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
        id<MTLCommandBuffer> a = [q commandBufferWithUnretainedReferences], b = [aux commandBuffer];
        CHECK(other && sampler && a && !a.retainedReferences && b && b.retainedReferences);
        [a encodeWaitForEvent:gate value:1];
        change(reg, other, 1);
        @autoreleasepool {
            id<MTLTexture> target = [dev newTextureWithDescriptor:td];
            id<MTLTexture> view = [parent newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm];
            CHECK(target && view && view != sibling && view.parentTexture == parent);
            weakView = view; weakTarget = target;
            MTLRenderPassDescriptor *rp = pass(target);
            change(reg, target, 1);
            CHECK(!nv_legacy_present_begin(reg,q,a,rp,nil,view,pipeline,sampler));
            change(reg, parent, 1);
            CHECK(!nv_legacy_present_begin(reg,q,a,rp,nil,target,pipeline,sampler));
            change(reg,target,0);
            CHECK(!nv_legacy_present_begin(reg,q,a,rp,nil,view,pipeline,sampler));
            change(reg,target,1);
            CHECK(!nv_legacy_present_begin(reg,aux,a,rp,nil,view,pipeline,sampler));
            draw(a, nv_legacy_present_begin(reg,q,a,rp,nil,view,pipeline,sampler), target, out, 0, NO);
            CHECK(!nv_legacy_present_begin(reg,aux,b,rp,nil,other,pipeline,sampler));
            change(reg, target, 0);
        }
        [a commit];
        @autoreleasepool {
            CHECK(weakView && weakTarget && !nv_legacy_idle(reg,parent));
            change(reg,parent,0); change(reg,parent,1);
            CHECK(!nv_legacy_present_begin(reg,aux,b,pass(other),nil,sibling,pipeline,sampler));
        }
        gate.signaledValue = 1;
        [a waitUntilCompleted];
        CHECK(a.status == MTLCommandBufferStatusCompleted && nv_legacy_idle(reg,parent));
        draw(b, nv_legacy_present_begin(reg,aux,b,pass(other),nil,sibling,pipeline,sampler), other, out, 64, YES);
        change(reg,parent,0); change(reg,other,0);
        [b commit]; [b waitUntilCompleted];
        CHECK(b.status == MTLCommandBufferStatusCompleted && nv_legacy_idle(reg,parent));
    }
    BOOL released = NO;
    for (int j=0; j<100 && !released; j++) {
        @autoreleasepool { released = !weakView && !weakTarget && !weakParent; }
        if (!released) usleep(1000);
    }
    CHECK(released);
    for (int flip=0; flip<2; ++flip) for (int y=0; y<4; ++y) for (int x=0; x<4; ++x) {
        int index = 2 * ((flip ? 3-y : y) / 2) + x/2;
        CHECK(!memcmp((uint8_t *)out.contents + flip*64 + 4*(4*y+x), rgba+4*index, 4));
    }
}
#import <QuartzCore/CAMetalLayer.h>
// 不绑定窗口。检查实际 drawable 的帧缓冲限制和 GPU 完成状态，不声称物理屏幕已刷新。
static void check_layer(id<MTLCommandQueue> q, MTLRenderPipelineDescriptor *pd) {
    id<MTLDevice> dev = q.device;
    CAMetalLayer *layer = [CAMetalLayer layer];
    layer.device = dev;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = YES;
    layer.drawableSize = CGSizeMake(64,64);
    layer.allowsNextDrawableTimeout = YES;
    pd.colorAttachments[0].pixelFormat = layer.pixelFormat;
    id<MTLRenderPipelineState> pso = [dev newRenderPipelineStateWithDescriptor:pd error:nil];
    id<MTLSamplerState> sampler = [dev newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
    MTLTextureDescriptor *sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
    sd.usage = MTLTextureUsageShaderRead;
    sd.storageMode = MTLStorageModeShared;
    id<MTLTexture> src = [dev newTextureWithDescriptor:sd];
    CHECK(pso && sampler && src);
    NvLegacyRegistry *reg = [NvLegacyRegistry new];
    change(reg,src,1);
    id<MTLSharedEvent> gate = [dev newSharedEvent];
    CHECK(gate);
    for (int i = 0; i < 12; i++) @autoreleasepool {
        uint8_t color[] = {i*10,80,130,255};
        [src replaceRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0 withBytes:color bytesPerRow:4];
        id<CAMetalDrawable> dr = [layer nextDrawable];
        CHECK(dr && dr.texture.framebufferOnly);
        uint64_t pending = (uint64_t)i + 1;
        @autoreleasepool {
            id<MTLCommandBuffer> dropped = [q commandBuffer];
            CHECK(!nv_legacy_present_wait(dropped,nil,pending));
            CHECK(nv_legacy_present_wait(dropped,gate,pending));
            CHECK(!nv_legacy_present_begin(reg,q,dropped,pass(dr.texture),nil,src,pso,sampler));
            nv_legacy_present_submitted(dropped,&pending);
            CHECK(pending == (uint64_t)i + 1);
        }
        id<MTLCommandBuffer> cb = [q commandBuffer];
        CHECK(nv_legacy_present_wait(cb,gate,pending));
        CHECK(!nv_legacy_present_begin(reg,q,cb,pass(src),dr,src,pso,sampler));
        id<MTLRenderCommandEncoder> en = nv_legacy_present_begin(reg,q,cb,pass(dr.texture),dr,src,pso,sampler);
        CHECK(en);
        float uv[16] = {0,0,1,1};
        [en setFragmentBytes:uv length:sizeof uv atIndex:0];
        [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [en endEncoding];
        [cb presentDrawable:dr];
        [cb commit];
        nv_legacy_present_submitted(cb,&pending);
        usleep(3000);
        BOOL waiting = cb.status < MTLCommandBufferStatusCompleted && !nv_legacy_idle(reg,src);
        gate.signaledValue = (uint64_t)i + 1;
        [cb waitUntilCompleted];
        CHECK(!pending && waiting && cb.status == MTLCommandBufferStatusCompleted && nv_legacy_idle(reg,src));
    }
    change(reg,src,0);
    printf("独立画布 12 次丢帧重试、共享事件等待、绘制和 GPU 完成通过\n");
}
int main(void) {
    alarm(20);
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> q = [dev newCommandQueue], aux = [dev newCommandQueue];
        CHECK(q && aux && q != aux);
        NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
            @"struct V {float4 p [[position]]; float2 uv;};\n"
            @"vertex V vs(uint i [[vertex_id]]) { float2 p=float2((i<<1)&2,i&2); V v; v.p=float4(p*2-1,0,1); v.uv=float2(p.x,1-p.y); return v; }\n"
            @"fragment float4 fs(V v [[stage_in]],texture2d<float> t [[texture(0)]],sampler s [[sampler(0)]],constant float4 &uv [[buffer(0)]]) {return t.sample(s,uv.xy+v.uv*uv.zw);}";
        MTLCompileOptions *opts = [MTLCompileOptions new]; opts.languageVersion = MTLLanguageVersion3_0;
        NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:source options:opts error:&err];
        if (!lib) NSLog(@"MSL 编译失败：%@",err);
        CHECK(lib);
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vs"];
        pd.fragmentFunction = [lib newFunctionWithName:@"fs"];
        pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
        id<MTLRenderPipelineState> pipeline = [dev newRenderPipelineStateWithDescriptor:pd error:&err];
        CHECK(pipeline);
        for (int i=0; i<24; ++i) @autoreleasepool { run(q,aux,pipeline,32+i); }
        check_layer(q,pd);
        printf("%s，24 轮双队列纹理绘制，正向与翻转共 768 像素正确，视图冲突、完成后交接和释放通过\n", dev.name.UTF8String);
    }
    return 0;
}
