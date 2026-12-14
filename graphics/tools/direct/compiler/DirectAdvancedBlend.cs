// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using System;
using System.Collections.Generic;
using S2A.AdvancedBlend;

namespace S2A.DirectCompiler
{
    // NVN 高级混合（颜色目标 0）在片元里自算：设备没有 VK_EXT_blend_operation_advanced，或者它的能力位覆盖不到这一笔
    //   （Adreno 830 / 740：只有基本 15 种、只认预乘源、不相关重叠、非一致；天玑 9200 / 9300 没有这个扩展）。
    // 做法同 S2Harmony #65（那边在翻译器 EmitterContext 里插），这里改成对 Ryujinx 产出的片元 SPIR-V 1.3 做后处理，
    //   不进翻译器：翻译器指纹 xfp 不变，苹果和安卓玩家机上已经翻好的着色器都不用重译。
    //   · 加一个目标快照（combined image sampler，set / binding 由分配器的 framebuffer 绑定给；宿主绑本笔之前的颜色目标 0，
    //     后端反馈快照在画前拷，见 rp_draw.c NVN_RB_FBC）；
    //   · 入口函数的每个 OpReturn 之前：读回颜色输出 0（片元算出的源色）、按 FragCoord 取快照这一像素（目标色），
    //     套 graphics/nvn/advblend/S2AAdvancedBlend.cs 的公式（与苹果端同一份），把预乘结果写回输出 0；管线对目标 0 不再混合。
    // 只认 Ryujinx 的形状：Location 0、无 Component 修饰、Output 存储类的 float vec4 变量。认不出就返回 null，调用方不占绑定号，
    //   程序照常出、不带快照，回放按普通混合画并具名记账（advanced_blend_not_emulated），不猜。
    public static class DirectAdvancedBlend
    {
        private const uint OpExtInstImport = 11, OpExtInst = 12, OpMemoryModel = 14, OpEntryPoint = 15, OpTypeBool = 20, OpTypeInt = 21,
            OpTypeFloat = 22, OpTypeVector = 23, OpTypeImage = 25, OpTypeSampledImage = 27, OpTypePointer = 32, OpConstant = 43,
            OpFunction = 54, OpFunctionEnd = 56, OpVariable = 59, OpLoad = 61, OpStore = 62, OpDecorate = 71, OpVectorShuffle = 79,
            OpCompositeConstruct = 80, OpCompositeExtract = 81, OpImage = 100, OpImageFetch = 95, OpConvertFToS = 110,
            OpFAdd = 129, OpFSub = 131, OpFMul = 133, OpFDiv = 136, OpLogicalAnd = 167, OpSelect = 169,
            OpFOrdLessThan = 184, OpFOrdGreaterThan = 186, OpFOrdLessThanEqual = 188, OpFOrdGreaterThanEqual = 190, OpReturn = 253;
        private const uint ScUniformConstant = 0, ScInput = 1, ScOutput = 3;
        private const uint DecBuiltIn = 11, DecLocation = 30, DecComponent = 31, DecBinding = 33, DecSet = 34;
        private const uint BuiltInFragCoord = 15, ExecFragment = 4;
        private const uint GlslFAbs = 4, GlslSqrt = 31, GlslFMin = 37, GlslFMax = 40;

        /// <summary>模式在本实现的范围、片元 SPIR-V 是认得的形状：可以改写（调用方据此才去占 framebuffer 绑定号）。</summary>
        public static bool CanRewrite(byte[] spirv, int fact) =>
            S2AAdvancedBlend.Supported(fact & 0xff) && (fact >> 8 & 3) <= 2 && Module.Parse(spirv) is Module m && m.Find() != null;

        /// <summary>
        /// fact：位 0–7 模式、8–9 重叠（0 不相关 / 1 不交 / 2 相交）、10 源已预乘（同 nvk_shader.c adv_blend_fact）。
        /// set / binding：目标快照的描述符位置。认不出形状返回 null。
        /// </summary>
        public static byte[] Rewrite(byte[] spirv, int fact, int set, int binding)
        {
            int mode = fact & 0xff, overlap = fact >> 8 & 3; bool premulSrc = (fact >> 10 & 1) != 0;
            if (!S2AAdvancedBlend.Supported(mode) || overlap > 2) return null;
            Module m = Module.Parse(spirv);
            Shape s = m?.Find();
            if (s == null) return null;
            return m.Emit(s, mode, overlap, premulSrc, (uint)set, (uint)binding);
        }

        private sealed class Shape
        {
            public uint EntryFunc, OutVar, FragCoordVar, GlslImport;
            public int EntryIndex;                      // OpEntryPoint 在指令表里的位置
            public uint TFloat, TInt, TBool, TV2, TIv2, TV4, TImage, TSampled, TPtrSampled, TPtrInV4;
        }

        private sealed class Module
        {
            public uint[] Header;
            public List<uint[]> Ins = new();

            public static Module Parse(byte[] spv)
            {
                if (spv == null || spv.Length < 20 || spv.Length % 4 != 0) return null;
                uint[] w = new uint[spv.Length / 4];
                Buffer.BlockCopy(spv, 0, w, 0, spv.Length);
                if (w[0] != 0x07230203 || w[1] != 0x00010300) return null;
                var m = new Module { Header = w[..5] };
                for (int i = 5; i < w.Length;)
                {
                    int n = (int)(w[i] >> 16);
                    if (n == 0 || i + n > w.Length) return null;
                    m.Ins.Add(w[i..(i + n)]);
                    i += n;
                }
                return m;
            }

            private static uint Op(uint[] x) => x[0] & 0xFFFF;

            // 认形状、记下已有的类型（SPIR-V 不许重复声明同一种标量 / 向量 / 图像类型，只能复用）
            public Shape Find()
            {
                var s = new Shape();
                var loc0 = new HashSet<uint>(); var component = new HashSet<uint>(); var fragCoord = new HashSet<uint>();
                var ptr = new Dictionary<uint, (uint sc, uint type)>(); var vec = new Dictionary<uint, (uint comp, uint n)>();
                uint fragEntries = 0;
                for (int k = 0; k < Ins.Count; k++)
                {
                    uint[] x = Ins[k]; uint op = Op(x);
                    if (op == OpEntryPoint && x.Length >= 4 && x[1] == ExecFragment) { s.EntryFunc = x[2]; s.EntryIndex = k; fragEntries++; }
                    else if (op == OpEntryPoint) return null;   // 一个模块里还有别的入口：不认
                    else if (op == OpExtInstImport && x.Length >= 3 && Str(x, 2) == "GLSL.std.450") s.GlslImport = x[1];
                    else if (op == OpDecorate && x.Length >= 4 && x[2] == DecLocation && x[3] == 0) loc0.Add(x[1]);
                    else if (op == OpDecorate && x.Length >= 4 && x[2] == DecComponent) component.Add(x[1]);
                    else if (op == OpDecorate && x.Length >= 4 && x[2] == DecBuiltIn && x[3] == BuiltInFragCoord) fragCoord.Add(x[1]);
                    else if (op == OpTypeFloat && x.Length == 3 && x[2] == 32) s.TFloat = x[1];
                    else if (op == OpTypeInt && x.Length == 4 && x[2] == 32 && x[3] == 1) s.TInt = x[1];
                    else if (op == OpTypeBool) s.TBool = x[1];
                    else if (op == OpTypeVector && x.Length == 4) vec[x[1]] = (x[2], x[3]);
                    else if (op == OpTypePointer && x.Length == 4) ptr[x[1]] = (x[2], x[3]);
                }
                if (fragEntries != 1) return null;
                foreach (var v in vec)
                {
                    if (v.Value.comp == s.TFloat && s.TFloat != 0 && v.Value.n == 4) s.TV4 = v.Key;
                    if (v.Value.comp == s.TFloat && s.TFloat != 0 && v.Value.n == 2) s.TV2 = v.Key;
                    if (v.Value.comp == s.TInt && s.TInt != 0 && v.Value.n == 2) s.TIv2 = v.Key;
                }
                foreach (uint[] x in Ins)
                {
                    if (Op(x) == OpTypeImage && x.Length == 9 && x[2] == s.TFloat && s.TFloat != 0 && x[3] == 1 /* 2D */ && x[4] == 0 && x[5] == 0 &&
                        x[6] == 0 && x[7] == 1 && x[8] == 0) s.TImage = x[1];
                }
                foreach (uint[] x in Ins)
                    if (Op(x) == OpTypeSampledImage && x.Length == 3 && x[2] == s.TImage && s.TImage != 0) s.TSampled = x[1];
                foreach (var p in ptr)
                {
                    if (p.Value.sc == ScUniformConstant && p.Value.type == s.TSampled && s.TSampled != 0) s.TPtrSampled = p.Key;
                    if (p.Value.sc == ScInput && p.Value.type == s.TV4 && s.TV4 != 0) s.TPtrInV4 = p.Key;
                }
                // 输出 0：Location 0、无 Component、Output 存储类、float vec4（全局变量，函数体之前）
                foreach (uint[] x in Ins)
                {
                    if (Op(x) == OpFunction) break;
                    if (Op(x) != OpVariable || x.Length < 4) continue;
                    if (!ptr.TryGetValue(x[1], out var pt)) continue;
                    if (x[3] == ScOutput && loc0.Contains(x[2]))
                    {
                        if (component.Contains(x[2]) || pt.type != s.TV4 || s.TV4 == 0 || s.OutVar != 0) return null;
                        s.OutVar = x[2];
                    }
                    if (x[3] == ScInput && fragCoord.Contains(x[2]) && pt.type == s.TV4 && s.TV4 != 0) s.FragCoordVar = x[2];
                }
                if (s.OutVar == 0 || s.EntryFunc == 0) return null;
                // 入口函数里至少一处 OpReturn（片元只走 OpKill 的不改）
                bool inEntry = false; int returns = 0;
                foreach (uint[] x in Ins)
                {
                    if (Op(x) == OpFunction) inEntry = x.Length >= 3 && x[2] == s.EntryFunc;
                    else if (Op(x) == OpFunctionEnd) inEntry = false;
                    else if (inEntry && Op(x) == OpReturn) returns++;
                }
                return returns > 0 ? s : null;
            }

            private static string Str(uint[] x, int from)
            {
                var b = new byte[(x.Length - from) * 4];
                Buffer.BlockCopy(x, from * 4, b, 0, b.Length);
                int end = Array.IndexOf(b, (byte)0);
                return System.Text.Encoding.UTF8.GetString(b, 0, end < 0 ? b.Length : end);
            }

            private uint _bound;
            private uint Id() => _bound++;

            public byte[] Emit(Shape s, int mode, int overlap, bool premulSrc, uint set, uint binding)
            {
                _bound = Header[3];
                var types = new List<uint[]>();          // 追加在第一个函数之前（类型 / 常量 / 全局变量段）
                var decor = new List<uint[]>();          // 追加在最后一条修饰之后
                uint[] I(uint op, params uint[] a) { var r = new uint[a.Length + 1]; r[0] = (uint)(a.Length + 1) << 16 | op; Array.Copy(a, 0, r, 1, a.Length); return r; }
                if (s.TFloat == 0) { s.TFloat = Id(); types.Add(I(OpTypeFloat, s.TFloat, 32)); }
                if (s.TInt == 0) { s.TInt = Id(); types.Add(I(OpTypeInt, s.TInt, 32, 1)); }
                if (s.TBool == 0) { s.TBool = Id(); types.Add(I(OpTypeBool, s.TBool)); }
                if (s.TV4 == 0) { s.TV4 = Id(); types.Add(I(OpTypeVector, s.TV4, s.TFloat, 4)); }
                if (s.TV2 == 0) { s.TV2 = Id(); types.Add(I(OpTypeVector, s.TV2, s.TFloat, 2)); }
                if (s.TIv2 == 0) { s.TIv2 = Id(); types.Add(I(OpTypeVector, s.TIv2, s.TInt, 2)); }
                if (s.TImage == 0) { s.TImage = Id(); types.Add(I(OpTypeImage, s.TImage, s.TFloat, 1, 0, 0, 0, 1, 0)); }
                if (s.TSampled == 0) { s.TSampled = Id(); types.Add(I(OpTypeSampledImage, s.TSampled, s.TImage)); }
                if (s.TPtrSampled == 0) { s.TPtrSampled = Id(); types.Add(I(OpTypePointer, s.TPtrSampled, ScUniformConstant, s.TSampled)); }
                uint fbVar = Id(); types.Add(I(OpVariable, s.TPtrSampled, fbVar, ScUniformConstant));
                decor.Add(I(OpDecorate, fbVar, DecSet, set)); decor.Add(I(OpDecorate, fbVar, DecBinding, binding));
                bool addFragCoord = s.FragCoordVar == 0;
                if (addFragCoord)
                {
                    if (s.TPtrInV4 == 0) { s.TPtrInV4 = Id(); types.Add(I(OpTypePointer, s.TPtrInV4, ScInput, s.TV4)); }
                    s.FragCoordVar = Id(); types.Add(I(OpVariable, s.TPtrInV4, s.FragCoordVar, ScInput));
                    decor.Add(I(OpDecorate, s.FragCoordVar, DecBuiltIn, BuiltInFragCoord));
                }
                uint glsl = s.GlslImport;
                uint[] glslImport = null;
                if (glsl == 0)
                {
                    glsl = Id();
                    var name = System.Text.Encoding.UTF8.GetBytes("GLSL.std.450");
                    int nw = name.Length / 4 + 1; var g = new uint[2 + nw];
                    g[0] = (uint)(2 + nw) << 16 | OpExtInstImport; g[1] = glsl;
                    var nb = new byte[nw * 4]; Array.Copy(name, nb, name.Length); Buffer.BlockCopy(nb, 0, g, 8, nb.Length);
                    glslImport = g;
                }
                var consts = new Dictionary<uint, uint>();
                uint F(float v)
                {
                    uint bits = BitConverter.SingleToUInt32Bits(v);
                    if (!consts.TryGetValue(bits, out uint id)) { id = Id(); consts[bits] = id; types.Add(I(OpConstant, s.TFloat, id, bits)); }
                    return id;
                }
                uint int0 = Id(); types.Add(I(OpConstant, s.TInt, int0, 0));

                // 一份公式代码，在每个 OpReturn 前各放一份（id 各自分配）
                List<uint[]> Body()
                {
                    var b = new List<uint[]>();
                    var o = new SpvOps(b, s, glsl, F, Id);
                    uint src = Id(); b.Add(I(OpLoad, s.TV4, src, s.OutVar));
                    uint fc = Id(); b.Add(I(OpLoad, s.TV4, fc, s.FragCoordVar));
                    uint xy = Id(); b.Add(I(OpVectorShuffle, s.TV2, xy, fc, fc, 0, 1));
                    uint ixy = Id(); b.Add(I(OpConvertFToS, s.TIv2, ixy, xy));
                    uint si = Id(); b.Add(I(OpLoad, s.TSampled, si, fbVar));
                    uint im = Id(); b.Add(I(OpImage, s.TImage, im, si));
                    uint dst = Id(); b.Add(I(OpImageFetch, s.TV4, dst, im, ixy, 2 /* Lod */, int0));
                    uint[] sv = new uint[4], dv = new uint[4];
                    for (uint c = 0; c < 4; c++)
                    {
                        sv[c] = Id(); b.Add(I(OpCompositeExtract, s.TFloat, sv[c], src, c));
                        dv[c] = Id(); b.Add(I(OpCompositeExtract, s.TFloat, dv[c], dst, c));
                    }
                    uint[] r = S2AAdvancedBlend.Blend(o, mode, overlap, premulSrc, sv, dv);
                    uint res = Id(); b.Add(I(OpCompositeConstruct, s.TV4, res, r[0], r[1], r[2], r[3]));
                    b.Add(I(OpStore, s.OutVar, res));
                    return b;
                }

                var outIns = new List<uint[]>();
                int lastDecor = -1, firstFunc = -1;
                for (int k = 0; k < Ins.Count; k++)
                {
                    uint op = Op(Ins[k]);
                    if (op == OpDecorate || op == 72 /* OpMemberDecorate */ || op == 73 || op == 74 || op == 75) lastDecor = k;
                    if (op == OpFunction && firstFunc < 0) firstFunc = k;
                }
                if (firstFunc < 0) return null;
                // 先把每个 OpReturn 前要插的公式代码都生成好：公式按需新建的常量要进上面的类型段，必须在抄出类型段之前全部登记
                var bodies = new Queue<List<uint[]>>();
                bool inEntry = false;
                foreach (uint[] x in Ins)
                {
                    if (Op(x) == OpFunction) inEntry = x.Length >= 3 && x[2] == s.EntryFunc;
                    else if (Op(x) == OpFunctionEnd) inEntry = false;
                    else if (inEntry && Op(x) == OpReturn) bodies.Enqueue(Body());
                }
                inEntry = false;
                for (int k = 0; k < Ins.Count; k++)
                {
                    uint[] x = Ins[k]; uint op = Op(x);
                    if (glslImport != null && op == OpMemoryModel) outIns.Add(glslImport);
                    if (k == firstFunc) outIns.AddRange(types);
                    if (op == OpFunction) inEntry = x.Length >= 3 && x[2] == s.EntryFunc;
                    else if (op == OpFunctionEnd) inEntry = false;
                    if (inEntry && op == OpReturn) outIns.AddRange(bodies.Dequeue());
                    if (k == s.EntryIndex && addFragCoord)
                    {
                        var e = new uint[x.Length + 1]; Array.Copy(x, e, x.Length); e[^1] = s.FragCoordVar;
                        e[0] = (uint)e.Length << 16 | OpEntryPoint; outIns.Add(e);   // SPIR-V 1.3 的入口接口只列 Input / Output：新加的 FragCoord 要登记
                    }
                    else outIns.Add(x);
                    if (k == lastDecor || (lastDecor < 0 && k + 1 == firstFunc)) outIns.AddRange(decor);
                }
                var words = new List<uint>(Header) { };
                words[3] = _bound;
                foreach (uint[] x in outIns) words.AddRange(x);
                var bytes = new byte[words.Count * 4];
                Buffer.BlockCopy(words.ToArray(), 0, bytes, 0, bytes.Length);
                return bytes;
            }
        }

        // S2AAdvancedBlend 的 SPIR-V 运算：每个运算追加一条指令、返回结果 id（标量 float / bool）
        private sealed class SpvOps : IS2ABlendOps<uint, uint>
        {
            private readonly List<uint[]> _b; private readonly Shape _s; private readonly uint _glsl;
            private readonly Func<float, uint> _c; private readonly Func<uint> _id;
            public SpvOps(List<uint[]> b, Shape s, uint glsl, Func<float, uint> c, Func<uint> id) { _b = b; _s = s; _glsl = glsl; _c = c; _id = id; }
            private uint Emit(uint op, uint type, params uint[] a)
            {
                uint r = _id(); var x = new uint[a.Length + 3]; x[0] = (uint)x.Length << 16 | op; x[1] = type; x[2] = r;
                Array.Copy(a, 0, x, 3, a.Length); _b.Add(x); return r;
            }
            private uint Ext(uint inst, params uint[] a) { var v = new uint[a.Length + 2]; v[0] = _glsl; v[1] = inst; Array.Copy(a, 0, v, 2, a.Length); return Emit(OpExtInst, _s.TFloat, v); }
            public uint C(float v) => _c(v);
            public uint Add(uint a, uint b) => Emit(OpFAdd, _s.TFloat, a, b);
            public uint Sub(uint a, uint b) => Emit(OpFSub, _s.TFloat, a, b);
            public uint Mul(uint a, uint b) => Emit(OpFMul, _s.TFloat, a, b);
            public uint Div(uint a, uint b) => Emit(OpFDiv, _s.TFloat, a, b);
            public uint Min(uint a, uint b) => Ext(GlslFMin, a, b);
            public uint Max(uint a, uint b) => Ext(GlslFMax, a, b);
            public uint Abs(uint a) => Ext(GlslFAbs, a);
            public uint Sqrt(uint a) => Ext(GlslSqrt, a);
            public uint Le(uint a, uint b) => Emit(OpFOrdLessThanEqual, _s.TBool, a, b);
            public uint Lt(uint a, uint b) => Emit(OpFOrdLessThan, _s.TBool, a, b);
            public uint Gt(uint a, uint b) => Emit(OpFOrdGreaterThan, _s.TBool, a, b);
            public uint Ge(uint a, uint b) => Emit(OpFOrdGreaterThanEqual, _s.TBool, a, b);
            public uint And(uint a, uint b) => Emit(OpLogicalAnd, _s.TBool, a, b);
            public uint Select(uint cond, uint t, uint f) => Emit(OpSelect, _s.TFloat, cond, t, f);
        }
    }
}
