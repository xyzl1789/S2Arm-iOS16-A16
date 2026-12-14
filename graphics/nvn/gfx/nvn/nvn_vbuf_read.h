// 顶点着色器真正取数的顶点流（#618 诊断包：顶点缓冲槽 5 不在任何池、整局约 420 万次「读零」）。
// 管线的顶点描述（nvn_mtl.m pso_desc / pso_key_norm）只为着色器声明的输入建属性，属性只引用它所在的流；
//   游戏绑着、但当前着色器的输入都不引用的流，GPU 一个字节也不取（真机的顶点取数同样经属性走：流地址只在有属性引用它时才被读）。
//   bind_vbufs 原先对 16 个槽「有地址就解析」：没被读的流指向已释放 / 从未登记的内存时，每次绘制都查一遍池表（查不到时整表线性扫）并报「读零」红，
//   把无害的残留绑定和真读零混在一起。这里给出要解析的流：着色器读的属性号 → 属性所在的流，格式 0 的属性不取数（pso_desc 走零缓冲）。
// 纯函数、不依赖 Metal / NVN 头，单测 tests/t_vbuf_read.c。
#pragma once
#include <stdint.h>

// attr_nvn[0..nv)：着色器读的 NVN 属性号（nvn_refl.v[].nvn）；attr_stream / attr_fmt[0..nattr)：当前绑的顶点属性状态（va_st.stream / .fmt）。
// 返回位 s = 流 s 会被取数；属性号越界（≥ nattr 或 ≥ 16）、格式 0、流号 ≥ 16 的都不算
static inline uint32_t nvn_vbuf_read_streams(const uint8_t *attr_nvn, int nv, const uint8_t *attr_stream, const uint8_t *attr_fmt, int nattr) {
    uint32_t m = 0;
    for (int v = 0; v < nv; v++) {
        int a = attr_nvn[v];
        if (a >= 16 || a >= nattr || !attr_fmt[a] || attr_stream[a] >= 16) continue;
        m |= 1u << attr_stream[a];
    }
    return m;
}

// 顶点布局缓存（#2303 提交路径 CPU：0.6.10 起 bind_vbufs 每笔绘制对每个取数的流再扫一遍全部属性、逐个查格式字节数算「属性读到的最远字节」，
//   格式字节数本身又是 16 项线性查表；属性状态在一帧几千笔绘制里很少变）。只由属性状态决定的两样按布局算一次，布局变了才重算：
//   reach[s] = 流 s 上各属性「偏移 + 一个元素的字节数」的最大值（没有属性 = 0；格式 0 的属性照样算，与原逐笔扫描同口径）；
//   abit[a] = 属性 a 取数的流位（属性号 ≥ nattr、格式 0、流号 ≥ 16 = 0），nvn_vbuf_read_streams 的逐属性那一步。
// attr_stream / attr_fmt / attr_off / attr_esz[0..nattr)：属性的流号、格式、偏移、一个元素的字节数（nvn_mtl.m vconv_size）；nattr 超过 16 按 16 算
typedef struct { uint32_t reach[16]; uint32_t abit[16]; } nvn_vlayout;
static inline void nvn_vlayout_build(nvn_vlayout *L, const uint8_t *attr_stream, const uint8_t *attr_fmt, const uint32_t *attr_off, const uint8_t *attr_esz, int nattr) {
    for (int i = 0; i < 16; i++) L->reach[i] = L->abit[i] = 0;
    int na = nattr < 16 ? nattr : 16;
    for (int a = 0; a < na; a++) {
        int s = attr_stream[a]; if (s >= 16) continue;
        uint32_t e = attr_off[a] + attr_esz[a]; if (e > L->reach[s]) L->reach[s] = e;
        if (attr_fmt[a]) L->abit[a] = 1u << s;
    }
}
// 与 nvn_vbuf_read_streams(attr_nvn, nv, …, nattr) 逐位相同：属性号 ≥ 16 不算，其余查 abit
static inline uint32_t nvn_vlayout_want(const nvn_vlayout *L, const uint8_t *attr_nvn, int nv) {
    uint32_t m = 0;
    for (int v = 0; v < nv; v++) { int a = attr_nvn[v]; if (a < 16) m |= L->abit[a]; }
    return m;
}
// 流 s 一个顶点起点之后任一属性读到的最远字节（bind_vbufs 的 ext）：步长与 reach 取大
static inline uint64_t nvn_vlayout_ext(const nvn_vlayout *L, int s, uint32_t stride) { return L->reach[s] > stride ? L->reach[s] : stride; }
