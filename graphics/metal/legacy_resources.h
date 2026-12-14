// SPDX-License-Identifier: Apache-2.0
#pragma once
#import <Metal/Metal.h>

// 每个编码器在 draw / dispatch 前声明本次间接访问的实际对象。不能从地址反推未登记的别名。
// 堆先于资源声明，避免 useHeap 覆盖写权限。堆本身不能代替可写资源或视图。
static inline BOOL s2a_m3_declare(id<MTLCommandBuffer> cb, id<MTLComputeCommandEncoder> compute,
                                 id<MTLRenderCommandEncoder> render, MTLRenderStages stages,
                                 NSArray<id<MTLResource>> *reads, NSArray<id<MTLResource>> *writes) {
    if (!cb || (!!compute == !!render) || (render && !stages) || (!reads.count && !writes.count)) return NO;
    NSMapTable *usage = [NSMapTable mapTableWithKeyOptions:NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality
                                            valueOptions:NSPointerFunctionsStrongMemory];
    NSHashTable *heaps = [NSHashTable hashTableWithOptions:NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality];
    for (int pass = 0; pass < 2; pass++) {
        for (id<MTLResource> r in (pass ? writes : reads)) {
            if (r.device != cb.device || r.storageMode == MTLStorageModeMemoryless || r.isAliasable) return NO;
            MTLResourceUsage bits = [[usage objectForKey:r] unsignedIntegerValue];
            bits |= pass ? MTLResourceUsageWrite : MTLResourceUsageRead;
            [usage setObject:@(bits) forKey:r];
            if (r.heap) [heaps addObject:r.heap];
        }
    }
    for (id<MTLHeap> h in heaps) {
        if (render) [render useHeap:h stages:stages];
        else [compute useHeap:h];
    }
    for (id<MTLResource> r in usage) {
        MTLResourceUsage bits = [[usage objectForKey:r] unsignedIntegerValue];
        if (render) [render useResource:r usage:bits stages:stages];
        else [compute useResource:r usage:bits];
    }
    // NVN / GAL 的无保留引用缓冲不会替我们延长寿命。每个缓冲各留一份，完成后随回调释放。
    // 调用方仍须禁止在途内存再分配、makeAliasable 或跨队列无栅栏复用。
    [cb addCompletedHandler:^(id<MTLCommandBuffer> finished) {
        (void)finished;
        (void)usage.count;
        (void)heaps.count;
    }];
    return YES;
}
