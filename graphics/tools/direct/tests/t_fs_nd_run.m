// t_fs_nd.py 的 GPU 半（S2A_ND：没有深度附件时片元不写深度，Dsh.cs ND_DECL）。用法：t_fs_nd_run <metal 文件> <入口>…
//   每个入口打：CASE <文件> <入口> FC <常量字典里有没有 S2A_ND>；CASE … <情形> OK|FAIL（建管线）；归档情形 ARCH OK|FAIL（加进二进制归档）
#import <Metal/Metal.h>
#include <stdio.h>
int main(int argc, char **argv) { @autoreleasepool {
    if (argc < 3) return 2;
    id<MTLDevice> d = MTLCreateSystemDefaultDevice(); NSError *e = nil;
    id<MTLLibrary> vl = [d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\nstruct VO { float4 p [[position]]; float4 m_0 [[user(locn0)]]; };\n"
        "vertex VO vs(uint i [[vertex_id]]) { VO o; o.p = float4(float(i & 1) * 2 - 1, float(i >> 1) * 2 - 1, 0, 1); o.m_0 = float4(1.5, 2, 3, 0.25); return o; }" options:nil error:&e];
    NSString *src = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:nil];
    id<MTLLibrary> lib = src ? [d newLibraryWithSource:src options:nil error:&e] : nil;
    if (!vl || !lib) { printf("LIB FAIL %s\n", e.localizedDescription.UTF8String); return 1; }
    for (int a = 2; a < argc; a++) {
        NSString *ent = @(argv[a]); id<MTLFunction> raw = [lib newFunctionWithName:ent];
        int has = 0; for (MTLFunctionConstant *fc in raw.functionConstantsDictionary.allValues) if (fc.index == 104 && [fc.name isEqualToString:@"S2A_ND"]) has = 1;   // 编号 104、名字是裸名（提到全局，没带键命名空间）
        printf("CASE %s FC %s\n", argv[a], has ? "ND" : "-");
        struct { const char *nm; int nd; int dep; int arch; } cs[] = { {"none_nodepth", -1, 0, 0}, {"nd1_nodepth", 1, 0, 1}, {"none_depth", -1, 1, 0}, {"nd1_depth", 1, 1, 0} };
        for (int c = 0; c < 4; c++) {
            MTLFunctionConstantValues *cv = [MTLFunctionConstantValues new]; if (cs[c].nd >= 0) { uint32_t v = cs[c].nd; [cv setConstantValue:&v type:MTLDataTypeUInt atIndex:104]; }   // 同宿主：按编号设
            e = nil; id<MTLFunction> fs = [lib newFunctionWithName:ent constantValues:cv error:&e];
            MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new]; rd.vertexFunction = [vl newFunctionWithName:@"vs"]; rd.fragmentFunction = fs;
            rd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float; rd.depthAttachmentPixelFormat = cs[c].dep ? MTLPixelFormatDepth32Float : MTLPixelFormatInvalid;
            id ps = fs ? [d newRenderPipelineStateWithDescriptor:rd error:&e] : nil;
            printf("CASE %s %s %s\n", argv[a], cs[c].nm, ps ? "OK" : "FAIL");
            if (cs[c].arch) { id<MTLBinaryArchive> ar = [d newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:nil];
                printf("CASE %s ARCH %s\n", argv[a], fs && [ar addRenderPipelineFunctionsWithDescriptor:rd error:nil] ? "OK" : "FAIL"); }
        }
    }
}}
