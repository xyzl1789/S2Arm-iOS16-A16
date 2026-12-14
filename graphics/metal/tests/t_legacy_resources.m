// SPDX-License-Identifier: Apache-2.0
// 独立运行，不启动宿主。用共享事件把 GPU 阻塞在第一次访问之前，清掉调用者的强引用。
#import "../legacy_resources.h"
#import "../msl_compat.h"
#include <stdio.h>
#include <unistd.h>

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "检查失败，行 %d：%s\n", __LINE__, #x); return 1; } } while (0)

static int run(id<MTLDevice> dev, id<MTLComputePipelineState> pipeline, id<MTLCommandQueue> queue, uint32_t seed) {
    id<MTLSharedEvent> gate = [dev newSharedEvent];
    id<MTLCommandBuffer> cb = [queue commandBufferWithUnretainedReferences];
    id<MTLBuffer> output = [dev newBufferWithLength:sizeof(uint32_t) options:MTLResourceStorageModeShared];
    REQUIRE(gate && cb && !cb.retainedReferences && output);
    [cb encodeWaitForEvent:gate value:1];
    __weak id<MTLBuffer> weakInput, weakArgs, weakTarget, weakControl;
    __weak id<MTLHeap> weakHeap;
    @autoreleasepool {
        MTLHeapDescriptor *hd = [MTLHeapDescriptor new];
        hd.storageMode = MTLStorageModeShared;
        hd.hazardTrackingMode = MTLHazardTrackingModeTracked;
        hd.size = 65536;
        id<MTLHeap> heap = [dev newHeapWithDescriptor:hd];
        id<MTLBuffer> target = [heap newBufferWithLength:4 options:MTLResourceStorageModeShared | MTLResourceHazardTrackingModeTracked];
        id<MTLBuffer> input = [dev newBufferWithBytes:&seed length:4 options:MTLResourceStorageModeShared];
        REQUIRE(input && target && target.heap == heap && input.gpuAddress && target.gpuAddress);
        *(uint32_t *)target.contents = 1;
        uint64_t addresses[] = {input.gpuAddress, target.gpuAddress};
        id<MTLBuffer> args = [dev newBufferWithBytes:addresses length:sizeof addresses options:MTLResourceStorageModeShared];
        id<MTLBuffer> control = [dev newBufferWithLength:4 options:MTLResourceStorageModeShared];
        REQUIRE(control && args);
        weakInput = input; weakArgs = args; weakTarget = target; weakHeap = heap; weakControl = control;
        id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
        REQUIRE(ce && !s2a_m3_declare(cb, ce, nil, 0, nil, nil));
        REQUIRE(s2a_m3_declare(cb, ce, nil, 0, @[args, input, target], @[target]));
        [ce setComputePipelineState:pipeline];
        [ce setBuffer:args offset:0 atIndex:0];
        [ce dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
        [ce endEncoding];
        id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
        REQUIRE(blit);
        [blit copyFromBuffer:target sourceOffset:0 toBuffer:output destinationOffset:0 size:4];
        [blit endEncoding];
    }
    @autoreleasepool {
        REQUIRE(!weakControl && weakInput && weakTarget && weakArgs && weakHeap);
    }
    [cb commit];
    // 对共享事件等待中的缓冲调用 waitUntilScheduled 可能等到事件放行，不能在放行线程阻塞。
    BOOL alive;
    @autoreleasepool {
        alive = cb.status < MTLCommandBufferStatusCompleted && weakInput && weakTarget && weakArgs && weakHeap;
    }
    gate.signaledValue = 1;
    [cb waitUntilCompleted];
    REQUIRE(alive && cb.status == MTLCommandBufferStatusCompleted);
    REQUIRE(*(uint32_t *)output.contents == seed + 1);
    return 0;
}

int main(void) {
    alarm(20);
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        REQUIRE(dev && dev.argumentBuffersSupport == MTLArgumentBuffersTier2);
        NSString *src = @"#include <metal_stdlib>\nusing namespace metal;\n"
            @"struct Args { device const uint *src; device uint *dst; };\n"
            @"kernel void sum(device const Args &a [[buffer(0)]]) { *a.dst += *a.src; }";
        MTLCompileOptions *opts = s2a_msl_options(NO);
        REQUIRE(opts.languageVersion == MTLLanguageVersion3_0);
        NSError *error = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:src options:opts error:&error];
        if (!lib) NSLog(@"编译失败：%@", error);
        REQUIRE(lib);
        id<MTLComputePipelineState> pipeline = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"sum"] error:&error];
        id<MTLCommandQueue> queue = [dev newCommandQueue];
        REQUIRE(pipeline && queue);
        for (uint32_t i = 0; i < 32; i++) @autoreleasepool {
            if (run(dev, pipeline, queue, 41 + i)) return 1;
        }
        printf("%s，MSL 3.0，32 次间接读写，读回 42 至 73，共享事件放行前资源与堆均在，未登记对照已释放\n", dev.name.UTF8String);
    }
    return 0;
}
