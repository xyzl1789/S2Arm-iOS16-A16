// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 独立编译此文件，只运行自写的资源测试。两队列分别模拟回放和同步读回。
#import "../gfx/nvn/nvn_legacy.h"
#include <stdio.h>
#include <unistd.h>

// 失败时尚可能有未结束的编码器，直接结束本测试进程，避免清理断言掩盖首个错误。
#define CHECK(...) do { if (!(__VA_ARGS__)) { fprintf(stderr, "检查失败，行 %d：%s\n", __LINE__, #__VA_ARGS__); fflush(stderr); _exit(1); } } while (0)

static void changes(NvLegacyRegistry *reg, NSArray *objects, int add) {
    res_op ops[8];
    if (objects.count > 8) abort();
    for (NSUInteger i = 0; i < objects.count; ++i) ops[i] = (res_op){(void *)CFBridgingRetain(objects[i]), add};
    nv_legacy_apply(reg, ops, objects.count);
    for (NSUInteger i = 0; i < objects.count; ++i) CFRelease(ops[i].o);
}

static int run(id<MTLCommandQueue> main, id<MTLCommandQueue> aux, id<MTLComputePipelineState> ps, uint32_t seed,
               id<MTLHeap> __weak *observedHeap, id<MTLBuffer> __weak *observedDst) {
    id<MTLDevice> dev = main.device;
    NvLegacyRegistry *reg = [NvLegacyRegistry new];
    id<MTLSharedEvent> gate = [dev newSharedEvent];
    id<MTLBuffer> out = [dev newBufferWithLength:4 options:MTLResourceStorageModeShared];
    id<MTLBuffer> independent = [dev newBufferWithBytes:&seed length:4 options:MTLResourceStorageModeShared];
    id<MTLBuffer> result = [dev newBufferWithLength:4 options:MTLResourceStorageModeShared];
    CHECK(gate && out && independent && result);
    MTLHeapDescriptor *hd = [MTLHeapDescriptor new];
    hd.size = 65536;
    hd.storageMode = MTLStorageModeShared;
    hd.hazardTrackingMode = MTLHazardTrackingModeTracked;
    id<MTLHeap> heap = [dev newHeapWithDescriptor:hd];
    MTLResourceOptions opt = MTLResourceStorageModeShared | MTLResourceHazardTrackingModeTracked;
    id<MTLBuffer> dst = [heap newBufferWithLength:4 options:opt];
    id<MTLBuffer> sibling = [heap newBufferWithLength:4 options:opt];
    CHECK(dst && sibling && dst.gpuAddress);
    *observedHeap = heap;
    *observedDst = dst;
    changes(reg, @[sibling, out, independent, result], 1);
    // 与 NVN 的 res_add 一致，普通缓冲只登记对象本身，自动堆从缓冲取得。
    CHECK(![reg->live containsObject:heap]);
    __weak id<MTLBuffer> weakArgs, weakSrc;
    @autoreleasepool {
        id<MTLCommandBuffer> a = [main commandBufferWithUnretainedReferences];
        id<MTLCommandBuffer> b = [aux commandBufferWithUnretainedReferences];
        CHECK(a && b && !a.retainedReferences && !b.retainedReferences);
        [a encodeWaitForEvent:gate value:1];
        id<MTLComputeCommandEncoder> ce = [a computeCommandEncoder];
        id<MTLBlitCommandEncoder> be = [b blitCommandEncoder];
        CHECK(ce && be);
        @autoreleasepool {
            id<MTLBuffer> src = [dev newBufferWithBytes:&seed length:4 options:MTLResourceStorageModeShared];
            uint64_t addr[] = {src.gpuAddress, dst.gpuAddress};
            id<MTLBuffer> args = [dev newBufferWithBytes:addr length:sizeof addr options:MTLResourceStorageModeShared];
            CHECK(src && args && src.gpuAddress);
            weakArgs = args; weakSrc = src;
            CHECK(nv_legacy_word(src, (__bridge void *)src, addr[0], 0));
            CHECK(!nv_legacy_word(src, (__bridge void *)dst, addr[0], 0));
            CHECK(!nv_legacy_word(src, (__bridge void *)src, addr[0] + 1, 1));
            CHECK(!nv_legacy_word(src, (__bridge void *)src, addr[0] + 4, 4));
            CHECK(!nv_legacy_word(src, (__bridge void *)src, addr[0], NSUIntegerMax));
            changes(reg, @[src, args], 1);
            // 只有堆，没有目标登记。在一次提交中按顺序增、删、再增。
            CHECK(!nv_legacy_use(reg, main, a, ce, NVLegacyCompute, @[src, args], @[dst]));
            res_op ops[] = {{(__bridge void *)dst, 1}, {(__bridge void *)dst, 0}, {(__bridge void *)dst, 1}};
            nv_legacy_apply(reg, ops, 3);
            CHECK(!nv_legacy_use(reg, aux, a, ce, NVLegacyCompute, @[src, args], @[dst]));
            CHECK(!nv_legacy_use(reg, main, a, ce, NVLegacyBlit, @[src], @[dst]));
            CHECK(nv_legacy_use(reg, main, a, ce, NVLegacyCompute, @[src, args], @[dst]));
            [ce setComputePipelineState:ps];
            [ce setBuffer:args offset:0 atIndex:0];
            [ce dispatchThreads:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
            [ce endEncoding];
            changes(reg, @[src, args, dst], 0);
            CHECK(!nv_legacy_use(reg, aux, b, be, NVLegacyBlit, @[src], @[out]));
        }
        [a commit];
        @autoreleasepool {
            CHECK(weakArgs && weakSrc && !nv_legacy_idle(reg, heap));
            changes(reg, @[dst], 1);
            CHECK(!nv_legacy_use(reg, aux, b, be, NVLegacyBlit, @[dst], @[out]));
            CHECK(!nv_legacy_use(reg, aux, b, be, NVLegacyBlit, @[sibling], @[out]));
            // 纯写填充必须走登记；同一编码器稍后追加拷贝，再次核实对象。
            CHECK(nv_legacy_use(reg, aux, b, be, NVLegacyBlit, @[], @[out]));
            [be fillBuffer:out range:NSMakeRange(0, 4) value:0x5a];
            CHECK(nv_legacy_use(reg, aux, b, be, NVLegacyBlit, @[independent], @[result]));
            [be copyFromBuffer:independent sourceOffset:0 toBuffer:result destinationOffset:0 size:4];
            [be endEncoding];
            [b commit]; [b waitUntilCompleted];
            CHECK(b.status == MTLCommandBufferStatusCompleted && *(uint32_t *)result.contents == seed);
            CHECK(*(uint32_t *)out.contents == 0x5a5a5a5a);
            CHECK(a.status < MTLCommandBufferStatusCompleted && !nv_legacy_idle(reg, heap));
        }
        gate.signaledValue = 1;
        [a waitUntilCompleted];
        CHECK(a.status == MTLCommandBufferStatusCompleted && nv_legacy_idle(reg, heap));
    }
    // waitUntilCompleted 等到回调执行完，驱动线程清理回调对象可能稍晚。每次探测单独排空临时引用。
    BOOL released = NO;
    for (int i = 0; i < 100 && !released; ++i) {
        @autoreleasepool { released = !weakSrc && !weakArgs; }
        if (!released) usleep(1000);
    }
    CHECK(released);
    id<MTLCommandBuffer> read = [aux commandBufferWithUnretainedReferences];
    id<MTLBlitCommandEncoder> blit = [read blitCommandEncoder];
    CHECK(nv_legacy_use(reg, aux, read, blit, NVLegacyBlit, @[dst], @[out]));
    [blit copyFromBuffer:dst sourceOffset:0 toBuffer:out destinationOffset:0 size:4];
    [blit endEncoding];
    changes(reg, @[heap, dst, sibling, independent, result, out], 0);
    CHECK(!nv_legacy_idle(reg, heap));
    [read commit]; [read waitUntilCompleted];
    CHECK(read.status == MTLCommandBufferStatusCompleted && nv_legacy_idle(reg, heap));
    CHECK(*(uint32_t *)out.contents == seed + 1);
    return 0;
}

int main(void) {
    alarm(20);
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        CHECK(dev && dev.argumentBuffersSupport == MTLArgumentBuffersTier2);
        id<MTLCommandQueue> main = [dev newCommandQueue], aux = [dev newCommandQueue];
        CHECK(main && aux && main != aux);
        MTLCompileOptions *opts = [MTLCompileOptions new]; opts.languageVersion = MTLLanguageVersion3_0;
        NSError *err = nil;
        NSString *src = @"#include <metal_stdlib>\nusing namespace metal;\n"
            @"struct Args { device const uint *src; device uint *dst; };\n"
            @"kernel void copy_one(device const Args &a [[buffer(0)]]) { *a.dst = *a.src + 1; }";
        id<MTLLibrary> lib = [dev newLibraryWithSource:src options:opts error:&err];
        id<MTLComputePipelineState> ps = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"copy_one"] error:&err];
        CHECK(ps);
        for (unsigned i = 0; i < 24; i++) @autoreleasepool {
            __weak id<MTLHeap> heap;
            __weak id<MTLBuffer> dst;
            @autoreleasepool {
                if (run(main, aux, ps, 100 + i, &heap, &dst)) return 1;
            }
            BOOL released = NO;
            for (int j = 0; j < 100 && !released; j++) {
                @autoreleasepool { released = !heap && !dst; }
                if (!released) usleep(1000);
            }
            CHECK(released);
        }
        printf("%s，24 轮双队列并发，独立拷贝和间接计算读回 101 至 124，移除、同堆冲突、完成后交接均通过\n", dev.name.UTF8String);
    }
    return 0;
}
