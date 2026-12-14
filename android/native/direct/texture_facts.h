// F4.2B：NVN 纹理描述 → 统一编译器 program.textures[] 事实。
// 只输出能证明语义的组合：颜色格式 + 非 buffer 目标（rect 按上游 Texture2DRect 出 2d/不归一化）；
// 通用入口对 buffer、UI2F/I2F 与表外不可表达目标一律不输出；buffer 由专用事实入口表达。
// 运行时生产者可提供 buffer 事实，但在绑定路径接通前必须拒绝执行相应结果。
// handle 坐标：NVN 组合纹理表从 cbuf word 8（byte 0x20）起，每槽 8 字节 → handle = 8 + 2 * slot。
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define S2A_TEX_FORMAT_MAX 40
#define S2A_NVN_FORMAT_UNKNOWN 0xFFFFFFFFu   // 格式表里「Unknown」那一项的 NVN 值：不是任何真实 NVN 格式（表外格式按它出事实，见 texture_facts.c）
#define S2A_TEX_SAMPLER_MAX 24

// F4.2B：纹理注册表里的真实描述（由适配层 s2a_vk_adapter_tex_facts 提供，不建视图、不上传）。
// 放在这里而不是 mtl_vk_adapter.h：graphics 与 compute 的编译请求都消费它，且这个头必须能被
// 宿主测试编译（mtl_vk_adapter.h 依赖 android/native_window.h）。
struct s2a_vk_tex_facts {
    uint32_t nvn_format, nvn_target, layers, levels;
    int samples;
};

struct s2a_nvn_texture_fact {
    char format[S2A_TEX_FORMAT_MAX];    // Ryujinx Format 名（编译器 TextureFormat）
    char sampler_type[S2A_TEX_SAMPLER_MAX]; // "2d" / "2d-array" / "cube" ...
    int is_buffer;
    int normalized;
    uint32_t array_length;
};

// 未映射的格式/目标返回 -1 并写 why；调用方记录 gap，不写请求事实。
int s2a_nvn_texture_fact(uint32_t nvn_format, uint32_t nvn_target, uint32_t layers,
                         struct s2a_nvn_texture_fact *out, char *why, size_t why_size);

// 池里没登记描述符的号 / 槽的默认事实：与 Ryujinx TextureBindingsManager.GetTextureDescriptor 对齐（IsValidId = 0 <= id - pool_base < pool_n）。
//   池内（合法但没登记）按全零 TIC 解码 {1d, 不归一化}；池外（越过池容量 / 负号 / 池基址未知）按上游显式默认 {2d, 归一化}。
//   两种都是格式 Unknown、数组长度 1、非 buffer。图形 / 计算的组合槽和游戏常量缓冲里的贴图句柄共用这一个函数，口径只此一处。
//   返回 1 = 池内、0 = 池外（调用方区分两种事实 / 记账用）；out 可为 NULL（只要分类）。
int s2a_nvn_default_texture_fact(int64_t id, int32_t pool_base, uint32_t pool_n, struct s2a_nvn_texture_fact *out);

// BUFFER facts for the staged implementation. Producers must reject replay of
// the resulting buffer binding until texel views can be bound.
// array_length is descriptor count 1, not the texture's element count.
int s2a_nvn_texture_buffer_fact(uint32_t nvn_format, struct s2a_nvn_texture_fact *out,
                                char *why, size_t why_size);

// 供测试枚举：返回 0..n-1 的已映射 NVN 格式；-1 结束。
int s2a_nvn_texture_format_at(unsigned index, uint32_t *nvn_format, const char **name);

// 身份编码用：把上面产出的 Format/SamplerType 名字映回稳定小整数。
// 名字未知返回 -1；调用方必须明确失败（不能截断、不能退回只比 key）。
// 索引与正向表的固定顺序一致；追加名字时同步登记逆查槽，既有名字保持原下标。
int s2a_nvn_texture_format_index(const char *name, uint16_t *out);
int s2a_nvn_texture_target_index(const char *name, uint8_t *out);
// 身份解码用：稳定小整数 → 名字（与 *_index 同一张表；越界返回 -1）。
// 调用方必须再做一次 name → index 的往返校验：表里允许两个目标共享一个名字（"2d"），
// 只有编码器会产出的那个索引才是规范索引。
int s2a_nvn_texture_target_at(uint8_t index, const char **name);

#ifdef __cplusplus
}
#endif
