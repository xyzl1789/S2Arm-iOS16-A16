// NVN 高级混合（NV_blend_equation_advanced Rev 10）公式。照 S2Harmony #65（biglawine/S2Harmony，Ryujinx.Graphics.Shader/Translation/S2AAdvancedBlend.cs）搬来，
//   S2Arm 补了 PINLIGHT 与 HSL 四种（回馈鸿蒙）。苹果端不在翻译期出变体：由这份公式生成 graphics/nvn/gfx/nvn/nvn_advblend_gen.inc，宿主在片元首遇高级混合时
//   给这一个片元出带这一种模式的变体（nvn_advblend.inc）。放在翻译器目录外：翻译器指纹 xfp 收 Ryujinx.Graphics.Shader 下全部文件，放进去会让全体玩家
//   机上现编的片元各重译一次、出包 json 的 xfp 也变；这里只编进 DirectCompiler.Tests（单测与生成）
namespace S2A.AdvancedBlend
{
    /// <summary>
    /// S2A：NVN 高级混合（advanced blend，NV_blend_equation_advanced）的公式。设备没有 VK_EXT_blend_operation_advanced 时，
    /// 片元着色器读「本笔之前的目标」自己算，管线混合关掉直接写结果（见 EmitterContext.PrepareForReturn）。
    /// 公式逐字照 Khronos 注册表 NV_blend_equation_advanced（Revision 10）：Table X.1 重叠、X.2 通用式、X.4 非通用式。
    /// 对运算泛型：生产里 T 是 IR 操作数（生成 SPIR-V），单测里 T 是 float（按规范手算的期望核同一份代码）。
    /// </summary>
    public interface IS2ABlendOps<T, TB>
    {
        T C(float v);
        T Add(T a, T b);
        T Sub(T a, T b);
        T Mul(T a, T b);
        T Div(T a, T b);
        T Min(T a, T b);
        T Max(T a, T b);
        T Abs(T a);
        T Sqrt(T a);
        TB Le(T a, T b);
        TB Lt(T a, T b);
        TB Gt(T a, T b);
        TB Ge(T a, T b);
        TB And(TB a, TB b);
        T Select(TB cond, T ifTrue, T ifFalse);
    }

    public static class S2AAdvancedBlend
    {
        // NVNblendAdvancedMode（nvn.h）
        public const int Zero = 0x5, Src = 0x6, Dst = 0x7, SrcOver = 0x8, DstOver = 0x9, SrcIn = 0xA, DstIn = 0xB, SrcOut = 0xC, DstOut = 0xD,
            SrcAtop = 0xE, DstAtop = 0xF, Xor = 0x10, Plus = 0x11, PlusClamped = 0x12, PlusClampedAlpha = 0x13, PlusDarker = 0x14,
            Multiply = 0x15, Screen = 0x16, Overlay = 0x17, Darken = 0x18, Lighten = 0x19, ColorDodge = 0x1A, ColorBurn = 0x1B,
            HardLight = 0x1C, SoftLight = 0x1D, Difference = 0x1E, Minus = 0x1F, MinusClamped = 0x20, Exclusion = 0x21, Contrast = 0x22,
            Invert = 0x23, InvertRgb = 0x24, InvertOvg = 0x25, LinearDodge = 0x26, LinearBurn = 0x27, VividLight = 0x28, LinearLight = 0x29,
            PinLight = 0x2A, HardMix = 0x2B, Red = 0x2C, Green = 0x2D, Blue = 0x2E,
            HslHue = 0x2F, HslSaturation = 0x30, HslColor = 0x31, HslLuminosity = 0x32;

        // NVNblendAdvancedOverlap：0 = UNCORRELATED（缺省）、1 = DISJOINT、2 = CONJOINT
        public const int Uncorrelated = 0, Disjoint = 1, Conjoint = 2;

        /// <summary>
        /// 本实现覆盖的模式：NVNblendAdvancedMode 的全部（ZERO … HSL_LUMINOSITY）。PINLIGHT 照 Table X.2 原文四个分支（该行之后另起一行的「???」是表里的占位，
        /// 不是分支；在 Cd ∈ [0, 1] 上四个分支等于 Cs &lt; 0.5 ? min(Cd, 2Cs) : max(Cd, 2Cs − 1)）；HSL 四种照 Table X.3 与其 SetLum / SetLumSat / ClipColor
        /// （S2Arm 补，11-29）。
        /// </summary>
        public static bool Supported(int mode) => mode >= Zero && mode <= HslLuminosity;

        /// <summary>
        /// src / dst：片元输出与目标的 RGBA（目标恒按预乘）。premultipliedSrc：BLEND_PREMULTIPLIED_SRC。结果是预乘的 RGBA。
        /// </summary>
        public static T[] Blend<T, TB>(IS2ABlendOps<T, TB> o, int mode, int overlap, bool premultipliedSrc, T[] src, T[] dst)
        {
            T zero = o.C(0f), one = o.C(1f);
            T As = src[3], Ad = dst[3];

            // Table X.4：不走通用式，源按预乘形式（非预乘时乘 As），目标原样（已预乘）
            if (IsTableX4(mode)) return TableX4(o, mode, premultipliedSrc, src, dst);

            // Table X.1：重叠
            T p0, p1, p2;
            switch (overlap)
            {
                case Disjoint:
                    p0 = o.Max(o.Sub(o.Add(As, Ad), one), zero); p1 = o.Min(As, o.Sub(one, Ad)); p2 = o.Min(Ad, o.Sub(one, As)); break;
                case Conjoint:
                    p0 = o.Min(As, Ad); p1 = o.Max(o.Sub(As, Ad), zero); p2 = o.Max(o.Sub(Ad, As), zero); break;
                default:
                    p0 = o.Mul(As, Ad); p1 = o.Mul(As, o.Sub(one, Ad)); p2 = o.Mul(Ad, o.Sub(one, As)); break;
            }

            // 去预乘：源按 premultipliedSrc；目标恒预乘。alpha 为 0 时取 0
            TB asZero = o.Le(As, zero), adZero = o.Le(Ad, zero);
            (float x, float y, float z) = Xyz(mode);
            T[] res = new T[4], csv = new T[3], cdv = new T[3];
            for (int i = 0; i < 3; i++)
            {
                csv[i] = premultipliedSrc ? o.Select(asZero, zero, o.Div(src[i], As)) : src[i];
                cdv[i] = o.Select(adZero, zero, o.Div(dst[i], Ad));
            }
            T[] fv = IsHsl(mode) ? Hsl(o, mode, csv, cdv) : new[] { F(o, mode, csv[0], cdv[0]), F(o, mode, csv[1], cdv[1]), F(o, mode, csv[2], cdv[2]) };
            for (int i = 0; i < 3; i++)
                res[i] = o.Add(o.Add(o.Mul(fv[i], p0), o.Mul(o.Mul(o.C(y), csv[i]), p1)), o.Mul(o.Mul(o.C(z), cdv[i]), p2));
            res[3] = o.Add(o.Add(o.Mul(o.C(x), p0), o.Mul(o.C(y), p1)), o.Mul(o.C(z), p2));
            return res;
        }

        /// <summary>Table X.4（PLUS / MINUS / CONTRAST / INVERT_OVG / RED…）：源按预乘形式（premultipliedSrc 为假时乘 As），目标原样（已预乘）</summary>
        public static T[] TableX4<T, TB>(IS2ABlendOps<T, TB> o, int mode, bool premultipliedSrc, T[] src, T[] dst)
        {
            T zero = o.C(0f), one = o.C(1f);
            T As = src[3], Ad = dst[3];
            T[] s = new T[3];
            for (int i = 0; i < 3; i++) s[i] = premultipliedSrc ? src[i] : o.Mul(src[i], As);
            T[] r = new T[4];
            T sumA = o.Min(one, o.Add(As, Ad));
            for (int i = 0; i < 3; i++)
            {
                T d = dst[i];
                r[i] = mode switch
                {
                    Plus => o.Add(s[i], d),
                    PlusClamped => o.Min(one, o.Add(s[i], d)),
                    PlusClampedAlpha => o.Min(sumA, o.Add(s[i], d)),
                    PlusDarker => o.Max(zero, o.Sub(sumA, o.Add(o.Sub(As, s[i]), o.Sub(Ad, d)))),
                    Minus => o.Sub(d, s[i]),
                    MinusClamped => o.Max(zero, o.Sub(d, s[i])),
                    Contrast => o.Add(o.Mul(Ad, o.C(0.5f)), o.Mul(o.Mul(o.C(2f), o.Sub(d, o.Mul(Ad, o.C(0.5f)))), o.Sub(s[i], o.Mul(As, o.C(0.5f))))),
                    InvertOvg => o.Add(o.Mul(As, o.Sub(one, d)), o.Mul(o.Sub(one, As), d)),
                    Red => i == 0 ? s[0] : d,
                    Green => i == 1 ? s[1] : d,
                    _ /* Blue */ => i == 2 ? s[2] : d,
                };
            }
            r[3] = mode switch
            {
                Plus => o.Add(As, Ad),
                PlusClamped or PlusClampedAlpha or PlusDarker => sumA,
                Minus => o.Sub(Ad, As),
                MinusClamped => o.Max(zero, o.Sub(Ad, As)),
                Contrast or Red or Green or Blue => Ad,
                _ /* InvertOvg */ => o.Sub(o.Add(As, Ad), o.Mul(As, Ad)),
            };
            return r;
        }

        public static bool IsTableX4(int mode) => mode is Plus or PlusClamped or PlusClampedAlpha or PlusDarker or Minus or MinusClamped
            or Contrast or InvertOvg or Red or Green or Blue;

        // Table X.2 的 (X, Y, Z)
        public static (float, float, float) Xyz(int mode) => mode switch
        {
            Zero => (0, 0, 0),
            Src => (1, 1, 0),
            Dst => (1, 0, 1),
            SrcIn or DstIn => (1, 0, 0),
            SrcOut => (0, 1, 0),
            DstOut => (0, 0, 1),
            SrcAtop => (1, 0, 1),
            DstAtop => (1, 1, 0),
            Xor => (0, 1, 1),
            Invert or InvertRgb => (1, 0, 1),
            _ => (1, 1, 1),   // SRC_OVER / DST_OVER 与全部可分离模式
        };

        public static bool IsHsl(int mode) => mode is HslHue or HslSaturation or HslColor or HslLuminosity;

        // Table X.3 的 f(Cs, Cd)（三个分量一起算）：HUE = SetLumSat(Cs, Cd, Cd)、SATURATION = SetLumSat(Cd, Cs, Cd)、COLOR = SetLum(Cs, Cd)、LUMINOSITY = SetLum(Cd, Cs)。
        //   HslPlan 是这张表本身（0 = Cs、1 = Cd；lumSat 为假时用 b、l）：浮点 / IR 求值与苹果端生成的 MSL 都按它组合
        public static (bool lumSat, int b, int s, int l) HslPlan(int mode) => mode switch
        {
            HslHue => (true, 0, 1, 1),
            HslSaturation => (true, 1, 0, 1),
            HslColor => (false, 0, 1, 1),
            _ /* HslLuminosity */ => (false, 1, 0, 0),
        };

        public static T[] Hsl<T, TB>(IS2ABlendOps<T, TB> o, int mode, T[] cs, T[] cd)
        {
            (bool lumSat, int b, int s, int l) = HslPlan(mode);
            T[][] c = { cs, cd };
            return lumSat ? SetLumSat(o, c[b], c[s], c[l]) : SetLum(o, c[b], c[l]);
        }

        private static T Minv3<T, TB>(IS2ABlendOps<T, TB> o, T[] c) => o.Min(o.Min(c[0], c[1]), c[2]);
        private static T Maxv3<T, TB>(IS2ABlendOps<T, TB> o, T[] c) => o.Max(o.Max(c[0], c[1]), c[2]);
        private static T Lumv3<T, TB>(IS2ABlendOps<T, TB> o, T[] c) => o.Add(o.Add(o.Mul(c[0], o.C(0.30f)), o.Mul(c[1], o.C(0.59f))), o.Mul(c[2], o.C(0.11f)));

        // ClipColor（原文）：lum / mincol / maxcol 在入口按原色各算一次；mincol < 0 → color = lum + (color − lum)·lum / (lum − mincol)；
        //   随后 maxcol > 1 → color = lum + (color − lum)·(1 − lum) / (maxcol − lum)（这里的 color 是第一步之后的，maxcol 仍是入口那个）
        private static T[] ClipColor<T, TB>(IS2ABlendOps<T, TB> o, T[] c)
        {
            T zero = o.C(0f), one = o.C(1f);
            T lum = Lumv3(o, c), mn = Minv3(o, c), mx = Maxv3(o, c);
            TB neg = o.Lt(mn, zero);
            T[] a = new T[3];
            for (int i = 0; i < 3; i++) a[i] = o.Select(neg, o.Add(lum, o.Div(o.Mul(o.Sub(c[i], lum), lum), o.Sub(lum, mn))), c[i]);
            TB over = o.Gt(mx, one);
            T[] r = new T[3];
            for (int i = 0; i < 3; i++) r[i] = o.Select(over, o.Add(lum, o.Div(o.Mul(o.Sub(a[i], lum), o.Sub(one, lum)), o.Sub(mx, lum))), a[i]);
            return r;
        }

        // SetLum(cbase, clum)：color = cbase + (lum(clum) − lum(cbase))，再 ClipColor
        public static T[] SetLum<T, TB>(IS2ABlendOps<T, TB> o, T[] cbase, T[] clum)
        {
            T ld = o.Sub(Lumv3(o, clum), Lumv3(o, cbase));
            return ClipColor(o, new[] { o.Add(cbase[0], ld), o.Add(cbase[1], ld), o.Add(cbase[2], ld) });
        }

        // SetLumSat(cbase, csat, clum)：sat(cbase) > 0 → color = (cbase − min(cbase))·sat(csat) / sat(cbase)，否则 0；再 SetLum(color, clum)
        public static T[] SetLumSat<T, TB>(IS2ABlendOps<T, TB> o, T[] cbase, T[] csat, T[] clum)
        {
            T zero = o.C(0f);
            T minb = Minv3(o, cbase), sb = o.Sub(Maxv3(o, cbase), minb), ss = o.Sub(Maxv3(o, csat), Minv3(o, csat));
            TB pos = o.Gt(sb, zero);
            T[] c = new T[3];
            for (int i = 0; i < 3; i++) c[i] = o.Select(pos, o.Div(o.Mul(o.Sub(cbase[i], minb), ss), sb), zero);
            return SetLum(o, c, clum);
        }

        // Table X.2 的 f(Cs, Cd)
        public static T F<T, TB>(IS2ABlendOps<T, TB> o, int mode, T cs, T cd)
        {
            T zero = o.C(0f), one = o.C(1f), half = o.C(0.5f), two = o.C(2f);
            T twoCsCd = o.Mul(two, o.Mul(cs, cd));
            T screenish = o.Sub(one, o.Mul(two, o.Mul(o.Sub(one, cs), o.Sub(one, cd))));   // 1-2*(1-Cs)*(1-Cd)
            switch (mode)
            {
                case Zero: case SrcOut: case DstOut: case Xor: return zero;
                case Src: case SrcOver: case SrcIn: case SrcAtop: return cs;
                case Dst: case DstOver: case DstIn: case DstAtop: return cd;
                case Multiply: return o.Mul(cs, cd);
                case Screen: return o.Sub(o.Add(cs, cd), o.Mul(cs, cd));
                case Overlay: return o.Select(o.Le(cd, half), twoCsCd, screenish);
                case Darken: return o.Min(cs, cd);
                case Lighten: return o.Max(cs, cd);
                case ColorDodge:
                    return o.Select(o.Le(cd, zero), zero, o.Select(o.Lt(cs, one), o.Min(one, o.Div(cd, o.Sub(one, cs))), one));
                case ColorBurn:
                    return o.Select(o.Ge(cd, one), one, o.Select(o.Gt(cs, zero), o.Sub(one, o.Min(one, o.Div(o.Sub(one, cd), cs))), zero));
                case HardLight: return o.Select(o.Le(cs, half), twoCsCd, screenish);
                case SoftLight:
                    {
                        T a = o.Sub(cd, o.Mul(o.Mul(o.Sub(one, o.Mul(two, cs)), cd), o.Sub(one, cd)));
                        T k = o.Sub(o.Mul(two, cs), one);
                        T b = o.Add(cd, o.Mul(o.Mul(k, cd), o.Add(o.Mul(o.Sub(o.Mul(o.C(16f), cd), o.C(12f)), cd), o.C(3f))));
                        T c = o.Add(cd, o.Mul(k, o.Sub(o.Sqrt(cd), cd)));
                        return o.Select(o.Le(cs, half), a, o.Select(o.Le(cd, o.C(0.25f)), b, c));
                    }
                case Difference: return o.Abs(o.Sub(cd, cs));
                case Exclusion: return o.Sub(o.Add(cs, cd), o.Mul(o.Mul(two, cs), cd));
                case Invert: return o.Sub(one, cd);
                case InvertRgb: return o.Mul(cs, o.Sub(one, cd));
                case LinearDodge: { T s = o.Add(cs, cd); return o.Select(o.Le(s, one), s, one); }
                case LinearBurn: { T s = o.Add(cs, cd); return o.Select(o.Gt(s, one), o.Sub(s, one), zero); }
                case VividLight:
                    {
                        T lo = o.Sub(one, o.Min(one, o.Div(o.Sub(one, cd), o.Mul(two, cs))));   // 0 < Cs < 0.5
                        T hi = o.Min(one, o.Div(cd, o.Mul(two, o.Sub(one, cs))));              // 0.5 <= Cs < 1
                        return o.Select(o.Le(cs, zero), zero, o.Select(o.Lt(cs, half), lo, o.Select(o.Lt(cs, one), hi, one)));
                    }
                case LinearLight:
                    {
                        T s = o.Add(o.Mul(two, cs), cd);
                        return o.Select(o.Gt(s, two), one, o.Select(o.Gt(s, one), o.Sub(s, one), zero));
                    }
                case PinLight:
                    {
                        // Table X.2 原文四个分支：2Cs−1 > Cd 时 Cs < 0.5 → 0、否则 2Cs−1；2Cs−1 ≤ Cd 时 Cs < 0.5·Cd → 2Cs、否则 Cd
                        T t = o.Sub(o.Mul(two, cs), one);
                        return o.Select(o.Gt(t, cd), o.Select(o.Lt(cs, half), zero, t), o.Select(o.Lt(cs, o.Mul(half, cd)), o.Mul(two, cs), cd));
                    }
                case HardMix: return o.Select(o.Lt(o.Add(cs, cd), one), zero, one);
                default: throw new System.ArgumentException("advanced blend mode not implemented: 0x" + mode.ToString("x"));
            }
        }
    }
}
