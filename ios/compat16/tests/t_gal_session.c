// SPDX-License-Identifier: Apache-2.0
// 独立进程，链接与只读宿主同版的 GAL 和 DSX 静态库。仅用于 iOS 16.3–17。
#include "../../../graphics/metal/gal_abi.h"
#include "../../../graphics/metal/gal_backend_select.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void nxgal_test_be(int32_t out[5]);
void nxgal_test_m3enc(uint64_t out[8]);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "第 %d 行失败：%s\n", __LINE__, #x); return 1; } } while (0)

// 同时覆盖两个颜色附件、写掩码、裁剪和深度。整清可走加载动作，局部清屏必须画三角形。
static int check_partial_clear(int session) {
    enum { W = 64, H = 32 };
    nxgal_tex_info info = {W,H,1,1,1,1,1,4,36,0,1,{2,3,4,5}}; // RGBA8Unorm
    uint32_t colors[2] = {nxgal_tex_create(&info), nxgal_tex_create(&info)};
    info.format = 51; // D32Float
    uint32_t depth = nxgal_tex_create(&info);
    CHECK(colors[0] && colors[1] && depth);
    nxgal_set_render_targets(colors, 2, depth);
    nxgal_rect full = {0,0,W,H}, box = {5+session,3,19,11};
    nxgal_set_scissors(&full, 1);
    const float base[4] = {0,1,0,1}, fill[4] = {1,0,1,0};
    for (int i = 0; i < 2; ++i) nxgal_clear_color(i, 0, 1, 15, base);
    nxgal_clear_ds(0, 1, 0.75f, 1, 0, 0);
    nxgal_set_scissors(&box, 1);
    nxgal_clear_color(1, 0, 1, 5, fill);
    nxgal_clear_ds(0, 1, 0.25f, 1, 0, 0);
    uint8_t rgba[2][W*H][4];
    float z[W*H];
    for (int i = 0; i < 2; ++i)
        CHECK(nxgal_tex_get_data(colors[i], 0, 0, rgba[i], sizeof rgba[i]) == sizeof rgba[i]);
    CHECK(nxgal_tex_get_data(depth, 0, 0, z, sizeof z) == sizeof z);
    int bad[3] = {0};
    for (int p = 0; p < W*H; ++p) {
        int x = p % W, y = p / W;
        int inside = x >= box.x && x < box.x+box.w && y >= box.y && y < box.y+box.h;
        const uint8_t green[4] = {0,255,0,255}, white[4] = {255,255,255,255};
        bad[0] += memcmp(rgba[0][p], green, 4) != 0;
        bad[1] += memcmp(rgba[1][p], inside ? white : green, 4) != 0;
        bad[2] += z[p] != (inside ? 0.25f : 0.75f);
    }
    printf("第 %d 轮每附件 %d 像素，颜色 0、颜色 1、深度错误数分别为 %d、%d、%d\n", session+1, W*H, bad[0], bad[1], bad[2]);
    nxgal_set_render_targets(NULL, 0, 0);
    nxgal_tex_release(colors[0]); nxgal_tex_release(colors[1]); nxgal_tex_release(depth);
    CHECK(!bad[0] && !bad[1] && !bad[2]);
    return 0;
}

// 用不同方向的色阶同时区分放大、水平翻转、最近邻和线性采样。
static int check_scale(void) {
    nxgal_tex_info info = {2,2,1,1,1,1,1,4,36,0,1,{2,3,4,5}};
    uint32_t src = nxgal_tex_create(&info);
    info.width = info.height = 4;
    uint32_t dst = nxgal_tex_create(&info);
    CHECK(src && dst);
    const uint8_t input[16] = {0,0,0,255, 200,0,0,255, 0,200,0,255, 200,200,0,255};
    nxgal_tex_set_data(src, -1, -1, NULL, input, sizeof input);
    nxgal_rect from = {0,0,2,2}, to = {4,0,-4,4};
    const uint8_t values[2][4] = {{0,0,200,200}, {0,50,150,200}};
    for (int filter = 0; filter < 2; ++filter) {
        uint8_t result[4][4][4] = {0};
        nxgal_tex_set_data(dst, -1, -1, NULL, result, sizeof result);
        nxgal_tex_copy_region(src, dst, &from, &to, filter);
        CHECK(nxgal_tex_get_data(dst, 0, 0, result, sizeof result) == sizeof result);
        int bad = 0;
        for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
            const uint8_t expected[4] = {values[filter][3-x],values[filter][y],0,255};
            bad += memcmp(result[y][x], expected, 4) != 0;
        }
        printf("%s放大并翻转，16 个像素中 %d 个不符\n", filter ? "线性" : "最近邻", bad);
        CHECK(!bad);
    }
    nxgal_tex_release(src); nxgal_tex_release(dst);
    return 0;
}

int main(void) {
    alarm(40);
    CHECK(!unsetenv("NXGAL_M3_RUNTIME"));
    CHECK(nxgal_init(0) == -2);
    CHECK(!setenv("NXGAL_M3_RUNTIME", "1", 1));
    for (int session = 0; session < 2; ++session) {
        CHECK(nxgal_init(0) == 0 && nxgal_init(0) == 0);
        int32_t be[5] = {0};
        nxgal_test_be(be);
        CHECK(be[0] == GAL_BE_MTL3 && be[1] && !be[2] && !be[3] && !be[4]);
        uint64_t caps[4], enc[8];
        nxgal_device_caps(caps);
        CHECK(caps[1] && caps[2]);
        uint8_t data[4096], readback[4096];
        uint32_t src = nxgal_buf_create(sizeof data, 0), dst = nxgal_buf_create(sizeof data, 0);
        CHECK(src && dst && src != dst);
        for (unsigned n = 0; n < 16; ++n) {
            for (unsigned i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(n * 17 + i + session);
            memset(readback, 0, sizeof readback);
            nxgal_buf_set_data(src, 0, data, sizeof data);
            nxgal_buf_copy(src, dst, 0, 0, sizeof data);
            nxgal_test_m3enc(enc);
            CHECK(enc[0] == 2 || enc[7]);
            nxgal_flush();
            CHECK(nxgal_buf_get_data(dst, 0, sizeof readback, readback) == 0);
            CHECK(!memcmp(data, readback, sizeof data));
        }
        nxgal_buf_delete(src);
        nxgal_buf_delete(dst);
        CHECK(check_partial_clear(session) == 0);
        CHECK(check_scale() == 0);
        CHECK(nxgal_shutdown_session() == 0);
    }
    puts("完整 GAL 初始化和清理两次，32 轮拷贝读回共 131072 字节一致");
    return 0;
}
