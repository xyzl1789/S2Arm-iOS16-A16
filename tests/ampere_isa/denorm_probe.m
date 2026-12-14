// Metal fp32 非规格化数在本机 GPU 上冲不冲零（12-03；FTZ 比较前冲零模拟 InstEmitFloatComparison.FlushDenormal 的依据）。
//   用法：denorm_probe <metallib>（库里一支计算核 k，源码见 tests/ampere_isa_test.sh 末段，按出包的编译约定离线编）
//   核从缓冲读 2^-130（位型 0x00200000，正的非规格化数）和 1.0，写回 x == 0 与 x * 1 的位型。期望按 IEEE 手写、不跑被测：
//     （乘数也从缓冲读：写成常量 1.0f 编译器把 x * 1 折成 x，第二项只是原样写回输入——12-03 门禁 M4 Pro 因此读成「比较冲零、乘法保留」的假混合）
//     保留 → x==0 为 0、位型 0x00200000；冲零 → x==0 为 1、位型 0x00000000。两样对不上（只冲了一处）判红。
//   读数（12-03）：Apple M6 / macOS 27 在 relaxed、fast、-cl-denorms-are-zero、-fdenormal-fp-math=preserve-sign 下都保留（后两个参数写进了 AIR 属性，GPU 不理）；
//     Apple M4 Pro / macOS 27.0.1（门禁机）在 relaxed、fast、preserve-sign 下都冲零（比较与乘法一致）；
//     tests/ampere_isa/cases.py 记 11-05 M5 Max 冲零：不同代 GPU 不同，所以翻译器一律自己冲，不依赖 GPU
#import <Metal/Metal.h>
#include <string.h>
int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 2) { puts("用法：denorm_probe <metallib>"); return 2; }
        id<MTLDevice> d = MTLCreateSystemDefaultDevice(); NSError *e = nil;
        id<MTLLibrary> l = [d newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&e];
        id<MTLComputePipelineState> p = l ? [d newComputePipelineStateWithFunction:[l newFunctionWithName:@"k"] error:&e] : nil;
        if (!p) { printf("✗ 建不了管线：%s\n", e.description.UTF8String); return 1; }
        uint32_t bits = 0x00200000; float x[2] = {0, 1.0f}; memcpy(&x[0], &bits, 4);
        id<MTLBuffer> bi = [d newBufferWithBytes:x length:sizeof x options:MTLResourceStorageModeShared], bo = [d newBufferWithLength:8 options:MTLResourceStorageModeShared];
        id<MTLCommandBuffer> cb = [[d newCommandQueue] commandBuffer]; id<MTLComputeCommandEncoder> en = [cb computeCommandEncoder];
        [en setComputePipelineState:p]; [en setBuffer:bi offset:0 atIndex:0]; [en setBuffer:bo offset:0 atIndex:1];
        [en dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)]; [en endEncoding]; [cb commit]; [cb waitUntilCompleted];
        const uint32_t *o = bo.contents;
        const char *st = o[0] == 0 && o[1] == 0x00200000u ? "keep" : o[0] == 1 && o[1] == 0 ? "flush" : NULL;
        printf("%s %s（x==0 %u、x*1 位型 0x%08x）\n", d.name.UTF8String, st ? st : "mixed", o[0], o[1]);
        return st ? 0 : 1;
    }
}
