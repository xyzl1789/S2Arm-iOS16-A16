// 生成文件，勿手改：graphics/tools/direct/tests/compiler/Program.cs AdvBlendMsl（S2A_WRITE_ADVBLEND=1 重写），公式见 graphics/nvn/advblend/S2AAdvancedBlend.cs
static const char k_advb_hsl[] =
    "static inline float3 s2a_adv_setlum(float3 b, float3 l) { float t0 = l.x * 0.3f; float t1 = l.y * 0.59f; float t2 = t0 + t1; float t3 = l.z * 0.11f; float t4 = t2 + t3; float t5 = b.x * 0.3f; float t6 = b.y * 0.59f; float t7 = t5 + t6; float t8 = b.z * 0.11f; float t9 = t7 + t8; float t10 = t4 - t9; float t11 = b.x + t10; float t12 = b.y + t10; float t13 = b.z + t10; float t14 = t11 * 0.3f; float t15 = t12 * 0.59f; float t16 = t14 + t15; float t17 = t13 * 0.11f; float t18 = t16 + t17; float t19 = min(t11, t12); float t20 = min(t19, t13); float t21 = max(t11, t12); float t22 = max(t21, t13); bool t23 = t20 < 0.0f; float t24 = t11 - t18; float t25 = t24 * t18; float t26 = t18 - t20; float t27 = t25 / t26; float t28 = t18 + t27; float t29 = t23 ? t28 : t11; float t30 = t12 - t18; float t31 = t30 * t18; float t32 = t18 - t20; float t33 = t31 / t32; float t34 = t18 + t33; float t35 = t23 ? t34 : t12; float t36 = t13 - t18; float t37 = t36 * t18; float t38 = t18 - t20; float t39 = t37 / t38; float t40 = t18 + t39; float t41 = t23 ? t40 : t13; bool t42 = t22 > 1.0f; float t43 = t29 - t18; float t44 = 1.0f - t18; float t45 = t43 * t44; float t46 = t22 - t18; float t47 = t45 / t46; float t48 = t18 + t47; float t49 = t42 ? t48 : t29; float t50 = t35 - t18; float t51 = 1.0f - t18; float t52 = t50 * t51; float t53 = t22 - t18; float t54 = t52 / t53; float t55 = t18 + t54; float t56 = t42 ? t55 : t35; float t57 = t41 - t18; float t58 = 1.0f - t18; float t59 = t57 * t58; float t60 = t22 - t18; float t61 = t59 / t60; float t62 = t18 + t61; float t63 = t42 ? t62 : t41; return float3(t49, t56, t63); }\n"
    "static inline float3 s2a_adv_setlumsat(float3 b, float3 s, float3 l) { float t0 = min(b.x, b.y); float t1 = min(t0, b.z); float t2 = max(b.x, b.y); float t3 = max(t2, b.z); float t4 = t3 - t1; float t5 = max(s.x, s.y); float t6 = max(t5, s.z); float t7 = min(s.x, s.y); float t8 = min(t7, s.z); float t9 = t6 - t8; bool t10 = t4 > 0.0f; float t11 = b.x - t1; float t12 = t11 * t9; float t13 = t12 / t4; float t14 = t10 ? t13 : 0.0f; float t15 = b.y - t1; float t16 = t15 * t9; float t17 = t16 / t4; float t18 = t10 ? t17 : 0.0f; float t19 = b.z - t1; float t20 = t19 * t9; float t21 = t20 / t4; float t22 = t10 ? t21 : 0.0f; float t23 = l.x * 0.3f; float t24 = l.y * 0.59f; float t25 = t23 + t24; float t26 = l.z * 0.11f; float t27 = t25 + t26; float t28 = t14 * 0.3f; float t29 = t18 * 0.59f; float t30 = t28 + t29; float t31 = t22 * 0.11f; float t32 = t30 + t31; float t33 = t27 - t32; float t34 = t14 + t33; float t35 = t18 + t33; float t36 = t22 + t33; float t37 = t34 * 0.3f; float t38 = t35 * 0.59f; float t39 = t37 + t38; float t40 = t36 * 0.11f; float t41 = t39 + t40; float t42 = min(t34, t35); float t43 = min(t42, t36); float t44 = max(t34, t35); float t45 = max(t44, t36); bool t46 = t43 < 0.0f; float t47 = t34 - t41; float t48 = t47 * t41; float t49 = t41 - t43; float t50 = t48 / t49; float t51 = t41 + t50; float t52 = t46 ? t51 : t34; float t53 = t35 - t41; float t54 = t53 * t41; float t55 = t41 - t43; float t56 = t54 / t55; float t57 = t41 + t56; float t58 = t46 ? t57 : t35; float t59 = t36 - t41; float t60 = t59 * t41; float t61 = t41 - t43; float t62 = t60 / t61; float t63 = t41 + t62; float t64 = t46 ? t63 : t36; bool t65 = t45 > 1.0f; float t66 = t52 - t41; float t67 = 1.0f - t41; float t68 = t66 * t67; float t69 = t45 - t41; float t70 = t68 / t69; float t71 = t41 + t70; float t72 = t65 ? t71 : t52; float t73 = t58 - t41; float t74 = 1.0f - t41; float t75 = t73 * t74; float t76 = t45 - t41; float t77 = t75 / t76; float t78 = t41 + t77; float t79 = t65 ? t78 : t58; float t80 = t64 - t41; float t81 = 1.0f - t41; float t82 = t80 * t81; float t83 = t45 - t41; float t84 = t82 / t83; float t85 = t41 + t84; float t86 = t65 ? t85 : t64; return float3(t72, t79, t86); }\n"
;
static const struct { uint8_t mode, kind; const char *msl; } k_advb_gen[] = {
  {0x05, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return 0.0f; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(0.0f, 0.0f, 0.0f); }\n"
  },
  {0x06, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cs; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 0.0f); }\n"
  },
  {0x07, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cd; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 0.0f, 1.0f); }\n"
  },
  {0x08, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cs; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x09, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cd; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x0a, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cs; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 0.0f, 0.0f); }\n"
  },
  {0x0b, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cd; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 0.0f, 0.0f); }\n"
  },
  {0x0c, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return 0.0f; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(0.0f, 1.0f, 0.0f); }\n"
  },
  {0x0d, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return 0.0f; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(0.0f, 0.0f, 1.0f); }\n"
  },
  {0x0e, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cs; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 0.0f, 1.0f); }\n"
  },
  {0x0f, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return cd; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 0.0f); }\n"
  },
  {0x10, 0,
    "static inline float s2a_adv_f(float cs, float cd) {  return 0.0f; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(0.0f, 1.0f, 1.0f); }\n"
  },
  {0x11, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t2 = s.x + d.x; float t3 = s.y + d.y; float t4 = s.z + d.z; float t5 = s.w + d.w; return float4(t2, t3, t4, t5); }\n"
  },
  {0x12, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t0 = s.w + d.w; float t1 = min(1.0f, t0); float t2 = s.x + d.x; float t3 = min(1.0f, t2); float t4 = s.y + d.y; float t5 = min(1.0f, t4); float t6 = s.z + d.z; float t7 = min(1.0f, t6); return float4(t3, t5, t7, t1); }\n"
  },
  {0x13, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t0 = s.w + d.w; float t1 = min(1.0f, t0); float t2 = s.x + d.x; float t3 = min(t1, t2); float t4 = s.y + d.y; float t5 = min(t1, t4); float t6 = s.z + d.z; float t7 = min(t1, t6); return float4(t3, t5, t7, t1); }\n"
  },
  {0x14, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t0 = s.w + d.w; float t1 = min(1.0f, t0); float t2 = s.w - s.x; float t3 = d.w - d.x; float t4 = t2 + t3; float t5 = t1 - t4; float t6 = max(0.0f, t5); float t7 = s.w - s.y; float t8 = d.w - d.y; float t9 = t7 + t8; float t10 = t1 - t9; float t11 = max(0.0f, t10); float t12 = s.w - s.z; float t13 = d.w - d.z; float t14 = t12 + t13; float t15 = t1 - t14; float t16 = max(0.0f, t15); return float4(t6, t11, t16, t1); }\n"
  },
  {0x15, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = cs * cd; return t7; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x16, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = cs + cd; float t8 = cs * cd; float t9 = t7 - t8; return t9; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x17, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t0 = cs * cd; float t1 = 2.0f * t0; float t2 = 1.0f - cs; float t3 = 1.0f - cd; float t4 = t2 * t3; float t5 = 2.0f * t4; float t6 = 1.0f - t5; bool t7 = cd <= 0.5f; float t8 = t7 ? t1 : t6; return t8; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x18, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = min(cs, cd); return t7; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x19, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = max(cs, cd); return t7; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x1a, 0,
    "static inline float s2a_adv_f(float cs, float cd) { bool t7 = cd <= 0.0f; bool t8 = cs < 1.0f; float t9 = 1.0f - cs; float t10 = cd / t9; float t11 = min(1.0f, t10); float t12 = t8 ? t11 : 1.0f; float t13 = t7 ? 0.0f : t12; return t13; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x1b, 0,
    "static inline float s2a_adv_f(float cs, float cd) { bool t7 = cd >= 1.0f; bool t8 = cs > 0.0f; float t9 = 1.0f - cd; float t10 = t9 / cs; float t11 = min(1.0f, t10); float t12 = 1.0f - t11; float t13 = t8 ? t12 : 0.0f; float t14 = t7 ? 1.0f : t13; return t14; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x1c, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t0 = cs * cd; float t1 = 2.0f * t0; float t2 = 1.0f - cs; float t3 = 1.0f - cd; float t4 = t2 * t3; float t5 = 2.0f * t4; float t6 = 1.0f - t5; bool t7 = cs <= 0.5f; float t8 = t7 ? t1 : t6; return t8; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x1d, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = 2.0f * cs; float t8 = 1.0f - t7; float t9 = t8 * cd; float t10 = 1.0f - cd; float t11 = t9 * t10; float t12 = cd - t11; float t13 = 2.0f * cs; float t14 = t13 - 1.0f; float t15 = t14 * cd; float t16 = 16.0f * cd; float t17 = t16 - 12.0f; float t18 = t17 * cd; float t19 = t18 + 3.0f; float t20 = t15 * t19; float t21 = cd + t20; float t22 = sqrt(cd); float t23 = t22 - cd; float t24 = t14 * t23; float t25 = cd + t24; bool t26 = cs <= 0.5f; bool t27 = cd <= 0.25f; float t28 = t27 ? t21 : t25; float t29 = t26 ? t12 : t28; return t29; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x1e, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = cd - cs; float t8 = abs(t7); return t8; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x1f, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t2 = d.x - s.x; float t3 = d.y - s.y; float t4 = d.z - s.z; float t5 = d.w - s.w; return float4(t2, t3, t4, t5); }\n"
  },
  {0x20, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t2 = d.x - s.x; float t3 = max(0.0f, t2); float t4 = d.y - s.y; float t5 = max(0.0f, t4); float t6 = d.z - s.z; float t7 = max(0.0f, t6); float t8 = d.w - s.w; float t9 = max(0.0f, t8); return float4(t3, t5, t7, t9); }\n"
  },
  {0x21, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = cs + cd; float t8 = 2.0f * cs; float t9 = t8 * cd; float t10 = t7 - t9; return t10; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x22, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t2 = d.w * 0.5f; float t3 = d.w * 0.5f; float t4 = d.x - t3; float t5 = 2.0f * t4; float t6 = s.w * 0.5f; float t7 = s.x - t6; float t8 = t5 * t7; float t9 = t2 + t8; float t10 = d.w * 0.5f; float t11 = d.w * 0.5f; float t12 = d.y - t11; float t13 = 2.0f * t12; float t14 = s.w * 0.5f; float t15 = s.y - t14; float t16 = t13 * t15; float t17 = t10 + t16; float t18 = d.w * 0.5f; float t19 = d.w * 0.5f; float t20 = d.z - t19; float t21 = 2.0f * t20; float t22 = s.w * 0.5f; float t23 = s.z - t22; float t24 = t21 * t23; float t25 = t18 + t24; return float4(t9, t17, t25, d.w); }\n"
  },
  {0x23, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = 1.0f - cd; return t7; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 0.0f, 1.0f); }\n"
  },
  {0x24, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = 1.0f - cd; float t8 = cs * t7; return t8; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 0.0f, 1.0f); }\n"
  },
  {0x25, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) { float t2 = 1.0f - d.x; float t3 = s.w * t2; float t4 = 1.0f - s.w; float t5 = t4 * d.x; float t6 = t3 + t5; float t7 = 1.0f - d.y; float t8 = s.w * t7; float t9 = 1.0f - s.w; float t10 = t9 * d.y; float t11 = t8 + t10; float t12 = 1.0f - d.z; float t13 = s.w * t12; float t14 = 1.0f - s.w; float t15 = t14 * d.z; float t16 = t13 + t15; float t17 = s.w + d.w; float t18 = s.w * d.w; float t19 = t17 - t18; return float4(t6, t11, t16, t19); }\n"
  },
  {0x26, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = cs + cd; bool t8 = t7 <= 1.0f; float t9 = t8 ? t7 : 1.0f; return t9; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x27, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = cs + cd; bool t8 = t7 > 1.0f; float t9 = t7 - 1.0f; float t10 = t8 ? t9 : 0.0f; return t10; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x28, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = 1.0f - cd; float t8 = 2.0f * cs; float t9 = t7 / t8; float t10 = min(1.0f, t9); float t11 = 1.0f - t10; float t12 = 1.0f - cs; float t13 = 2.0f * t12; float t14 = cd / t13; float t15 = min(1.0f, t14); bool t16 = cs <= 0.0f; bool t17 = cs < 0.5f; bool t18 = cs < 1.0f; float t19 = t18 ? t15 : 1.0f; float t20 = t17 ? t11 : t19; float t21 = t16 ? 0.0f : t20; return t21; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x29, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = 2.0f * cs; float t8 = t7 + cd; bool t9 = t8 > 2.0f; bool t10 = t8 > 1.0f; float t11 = t8 - 1.0f; float t12 = t10 ? t11 : 0.0f; float t13 = t9 ? 1.0f : t12; return t13; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x2a, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = 2.0f * cs; float t8 = t7 - 1.0f; bool t9 = t8 > cd; bool t10 = cs < 0.5f; float t11 = t10 ? 0.0f : t8; float t12 = 0.5f * cd; bool t13 = cs < t12; float t14 = 2.0f * cs; float t15 = t13 ? t14 : cd; float t16 = t9 ? t11 : t15; return t16; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x2b, 0,
    "static inline float s2a_adv_f(float cs, float cd) { float t7 = cs + cd; bool t8 = t7 < 1.0f; float t9 = t8 ? 0.0f : 1.0f; return t9; }\n"
    "static inline float3 s2a_adv_xyz() { return float3(1.0f, 1.0f, 1.0f); }\n"
  },
  {0x2c, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) {  return float4(s.x, d.y, d.z, d.w); }\n"
  },
  {0x2d, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) {  return float4(d.x, s.y, d.z, d.w); }\n"
  },
  {0x2e, 2,
    "static inline float4 s2a_adv_x4(float4 s, float4 d) {  return float4(d.x, d.y, s.z, d.w); }\n"
  },
  {0x2f, 1,
    "static inline float3 s2a_adv_hsl(float3 cs, float3 cd) { return s2a_adv_setlumsat(cs, cd, cd); }\n"
  },
  {0x30, 1,
    "static inline float3 s2a_adv_hsl(float3 cs, float3 cd) { return s2a_adv_setlumsat(cd, cs, cd); }\n"
  },
  {0x31, 1,
    "static inline float3 s2a_adv_hsl(float3 cs, float3 cd) { return s2a_adv_setlum(cs, cd); }\n"
  },
  {0x32, 1,
    "static inline float3 s2a_adv_hsl(float3 cs, float3 cd) { return s2a_adv_setlum(cd, cs); }\n"
  },
};
