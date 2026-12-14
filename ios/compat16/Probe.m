// SPDX-License-Identifier: Apache-2.0
#import <UIKit/UIKit.h>
#import "../../graphics/nvn/host/display_compat.h"
#import "../../graphics/metal/legacy_resources.h"
#ifdef S2A_READONLY_HOST16
#import "../../graphics/metal/gal_present16.h"
extern int gal_probe_window16(void);

static NSURL *presentLibrary(void) {
    NSURL *dir = [NSBundle.mainBundle.resourceURL URLByAppendingPathComponent:@"gal_helpers/m3" isDirectory:YES];
    NSArray *files = [NSFileManager.defaultManager contentsOfDirectoryAtURL:dir includingPropertiesForKeys:nil options:0 error:nil];
    NSURL *result = nil;
    for (NSURL *file in files) {
        if (![file.lastPathComponent hasPrefix:@"gal_helper_present."] || ![file.pathExtension isEqualToString:@"metallib"]) continue;
        if (result) return nil;
        result = file;
    }
    return result;
}
#endif

// 只用自有的 32 位整数与测试着色器。通过间接指针跨编码器传递 41 → 42，
// 再由片元阶段从堆缓冲中读回。只读宿主在定格完成后用独立显示队列采样。
NSString *s2a_compat_probe(CAMetalLayer *layer) {
    id<MTLDevice> dev = layer.device;
    if (!dev || dev.argumentBuffersSupport != MTLArgumentBuffersTier2) return @"设备不支持二级参数缓冲";
    NSURL *url = [NSBundle.mainBundle URLForResource:@"Probe" withExtension:@"metallib"];
    if (!url) return @"找不到离线着色器库，请重新构建兼容版。";
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithURL:url error:&err];
    if (!lib) return err.localizedDescription ?: @"离线着色器库加载失败";
    id<MTLFunction> inc = [lib newFunctionWithName:@"inc"];
    id<MTLFunction> vert = [lib newFunctionWithName:@"vert"];
    id<MTLFunction> frag = [lib newFunctionWithName:@"frag"];
    if (!inc || !vert || !frag) return @"离线着色器库缺少计算、顶点或片元入口。";
    id<MTLComputePipelineState> compute = [dev newComputePipelineStateWithFunction:inc error:&err];
    if (!compute) return err.localizedDescription ?: @"计算管线不可用";
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = vert;
    pd.fragmentFunction = frag;
    pd.colorAttachments[0].pixelFormat = layer.pixelFormat;
    id<MTLRenderPipelineState> render = [dev newRenderPipelineStateWithDescriptor:pd error:&err];
    if (!render) return err.localizedDescription ?: @"渲染管线不可用";

#ifdef S2A_READONLY_HOST16
    NSURL *presentURL = presentLibrary();
    if (!presentURL) return @"找不到唯一的 GAL 出图库，请重新安装完整的只读宿主。";
    id<MTLLibrary> gal = [dev newLibraryWithURL:presentURL error:&err];
    S2AGalPresent16 states = {0};
    if (!gal || !s2a_gal16_prepare(&states, gal, &err)) return err.localizedDescription ?: @"GAL 定格或出图管线不可用";
    id<MTLTexture> source = s2a_gal16_frame(dev, 96, 28);
    id<MTLTexture> frame = s2a_gal16_frame(dev, 96, 28);
    if (!source || !frame) return @"无法分配定格纹理";
#endif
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
#ifdef S2A_READONLY_HOST16
    id<MTLCommandQueue> display = [dev newCommandQueue];
    id<MTLCommandBuffer> screen = [display commandBufferWithUnretainedReferences];
    if (!screen || display == queue) return @"无法创建独立显示队列";
#else
    id<MTLCommandBuffer> screen = cb;
#endif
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
#ifdef S2A_READONLY_HOST16
    pass.colorAttachments[0].texture = source;
#else
    pass.colorAttachments[0].texture = drawable.texture;
#endif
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
#ifdef S2A_READONLY_HOST16
    if (!s2a_gal16_encode(cb, screen, &states, source, frame, drawable.texture, 0, 0, NO, NO))
        return @"GAL 定格或出图编码失败";
#endif
    [screen presentDrawable:drawable];
    // 无保留引用的命令缓冲需要管线和画布存活到完成。提交后不能再取 drawable.texture。
    [cb addCompletedHandler:^(id<MTLCommandBuffer> finished) {
        (void)finished; (void)compute; (void)render;
    }];
    [screen addCompletedHandler:^(id<MTLCommandBuffer> finished) {
        (void)finished; (void)drawable;
    }];
#ifdef S2A_READONLY_HOST16
    if (!s2a_gal16_submit(cb, screen)) return cb.error.localizedDescription ?: screen.error.localizedDescription ?: @"双队列出图失败";
#else
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted) return cb.error.localizedDescription ?: @"GPU 执行失败";
#endif
    if (*(uint32_t *)dst.contents != 42) return @"计算结果与预期 42 不符";
#ifdef S2A_READONLY_HOST16
    // 仅回读自有的定格图，不读取画布。Probe.metal 的绿色在 BGRA8 中对应下列四个字节。
    uint8_t pixels[28][96][4];
    const uint8_t expected[] = {102, 166, 0, 255};
    [frame getBytes:pixels bytesPerRow:sizeof pixels[0] fromRegion:MTLRegionMake2D(0, 0, 96, 28) mipmapLevel:0];
    for (unsigned y = 0; y < 28; ++y) for (unsigned x = 0; x < 96; ++x) {
        if (memcmp(pixels[y][x], expected, sizeof expected))
            return [NSString stringWithFormat:@"计算读回 42，GAL 定格像素（%u，%u）颜色不符。", x, y];
    }
    if (@available(iOS 18.0, *)) {
        return @"计算读回 42，GAL 定格像素校验通过，双队列出图完成。预览应为绿色。";
    }
    int result = gal_probe_window16();
    if (result < 0) {
        NSString *reason = result == -1 ? @"初始化失败" : result == -2 ? @"无法创建纹理" :
            result == -3 ? @"出图或读回失败" : result == -4 ? @"会话未能释放" :
            result == -5 ? @"检查正在运行" : @"离线辅助库不完整";
        return [NSString stringWithFormat:@"计算读回 42，完整 GAL %@。请重新打开应用再试。", reason];
    }
    if (result) return [NSString stringWithFormat:@"计算读回 42，完整 GAL 离屏 3072 个像素中 %d 个不符。", result];
    return @"计算读回 42，GAL 定格像素校验通过，双队列出图完成。完整 GAL 离屏 3072/3072，预览应为绿色。";
#else
    return @"计算读回 42，出图应为绿色。此检查仅覆盖一组缓冲。";
#endif
}
