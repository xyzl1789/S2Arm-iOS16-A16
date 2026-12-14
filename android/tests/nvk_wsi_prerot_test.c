// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Host unit test for WSI preTransform (4 corners x 4 orientations, physical scissor, and selection).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "wsi_prerot.h"

static int g_checks, g_fail;

static void check_cond(int cond, const char *msg) {
    g_checks++;
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        g_fail++;
    }
}

static int near_f(float a, float b) {
    return fabsf(a - b) < 1e-4f;
}

// Independent Vulkan §33.6.1 reference: given logical upright coordinate (lx, ly) on a W x H logical
// display, compute the physical swapchain pixel-center (px, py) such that the display engine's
// rotation for preTransform displays (px, py) at logical (lx, ly).
static void ref_logical_to_physical(
    float lx, float ly, float w, float h,
    VkSurfaceTransformFlagBitsKHR transform, float *px, float *py) {
    switch (transform) {
    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
        *px = h - ly;
        *py = lx;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
        *px = w - lx;
        *py = h - ly;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
        *px = ly;
        *py = w - lx;
        break;
    default:
        *px = lx;
        *py = ly;
        break;
    }
}

static void test_corners_and_scissor(void) {
    const float W = 1600.0f, H = 1000.0f;
    const VkExtent2D logical = {1600u, 1000u};
    const struct {
        VkSurfaceTransformFlagBitsKHR tf;
        const char *name;
        uint32_t exp_pw, exp_ph;
    } orientations[4] = {
        {VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,   "IDENTITY",   1600u, 1000u},
        {VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR,  "ROTATE_90",  1000u, 1600u},
        {VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR, "ROTATE_180", 1600u, 1000u},
        {VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR, "ROTATE_270", 1000u, 1600u},
    };
    const struct {
        const char *name;
        float lx, ly;
    } corners[4] = {
        {"TL", 0.5f,     0.5f},
        {"TR", W - 0.5f, 0.5f},
        {"BL", 0.5f,     H - 0.5f},
        {"BR", W - 0.5f, H - 0.5f},
    };

    for (unsigned oi = 0; oi < 4; oi++) {
        VkSurfaceTransformFlagBitsKHR tf = orientations[oi].tf;
        VkExtent2D phys = wsi_prerot_physical_extent(logical, tf);
        char msg[160];
        snprintf(msg, sizeof msg, "%s physical extent expected %ux%u got %ux%u",
                 orientations[oi].name, orientations[oi].exp_pw, orientations[oi].exp_ph,
                 phys.width, phys.height);
        check_cond(phys.width == orientations[oi].exp_pw && phys.height == orientations[oi].exp_ph, msg);

        for (unsigned ci = 0; ci < 4; ci++) {
            float px = 0.0f, py = 0.0f, ox = 0.0f, oy = 0.0f;
            ref_logical_to_physical(corners[ci].lx, corners[ci].ly, W, H, tf, &px, &py);
            wsi_prerot_frag_to_logical(px, py, W, H, tf, &ox, &oy);
            snprintf(msg, sizeof msg, "%s corner %s phys(%.1f,%.1f) -> logical(%.1f,%.1f) expected(%.1f,%.1f)",
                     orientations[oi].name, corners[ci].name, px, py, ox, oy, corners[ci].lx, corners[ci].ly);
            check_cond(near_f(ox, corners[ci].lx) && near_f(oy, corners[ci].ly), msg);
        }

        // Sub-rect (letterbox/pillarbox) scissor bounds check in physical & logical space.
        const int32_t dx = 120, dy = 80, dw = 1280, dh = 720;
        VkRect2D sc = wsi_prerot_scissor_rect(logical, dx, dy, dw, dh, tf);
        check_cond(sc.offset.x >= 0 && sc.offset.y >= 0 &&
                   (uint32_t)sc.offset.x + sc.extent.width <= phys.width &&
                   (uint32_t)sc.offset.y + sc.extent.height <= phys.height,
                   "scissor within physical extent");

        const float sx0 = (float)sc.offset.x, sy0 = (float)sc.offset.y;
        const float sx1 = sx0 + (float)sc.extent.width, sy1 = sy0 + (float)sc.extent.height;
        const float inner[4][2] = {
            {sx0 + 0.5f, sy0 + 0.5f},
            {sx1 - 0.5f, sy0 + 0.5f},
            {sx0 + 0.5f, sy1 - 0.5f},
            {sx1 - 0.5f, sy1 - 0.5f},
        };
        for (unsigned k = 0; k < 4; k++) {
            float lx = 0.0f, ly = 0.0f;
            wsi_prerot_frag_to_logical(inner[k][0], inner[k][1], W, H, tf, &lx, &ly);
            snprintf(msg, sizeof msg, "%s scissor inner[%u] -> logical(%.1f,%.1f) inside [%d,%d)x[%d,%d)",
                     orientations[oi].name, k, lx, ly, dx, dx + dw, dy, dy + dh);
            check_cond(lx >= (float)dx && lx < (float)(dx + dw) &&
                       ly >= (float)dy && ly < (float)(dy + dh), msg);
        }

        const float outer[4][2] = {
            {sx0 - 0.5f, 0.5f * (sy0 + sy1)},
            {sx1 + 0.5f, 0.5f * (sy0 + sy1)},
            {0.5f * (sx0 + sx1), sy0 - 0.5f},
            {0.5f * (sx0 + sx1), sy1 + 0.5f},
        };
        for (unsigned k = 0; k < 4; k++) {
            float lx = 0.0f, ly = 0.0f;
            wsi_prerot_frag_to_logical(outer[k][0], outer[k][1], W, H, tf, &lx, &ly);
            int inside = lx >= (float)dx && lx < (float)(dx + dw) &&
                         ly >= (float)dy && ly < (float)(dy + dh);
            snprintf(msg, sizeof msg, "%s scissor outer[%u] -> logical(%.1f,%.1f) must be outside sub-rect",
                     orientations[oi].name, k, lx, ly);
            check_cond(!inside, msg);
        }
    }
}

static void test_select_transform(void) {
    const VkSurfaceTransformFlagsKHR all_rot =
        VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR |
        VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR |
        VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR |
        VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR |
        VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_BIT_KHR;

    check_cond(wsi_prerot_select(VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, all_rot, 1) ==
               VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, "select IDENTITY enabled");
    check_cond(wsi_prerot_select(VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR, all_rot, 1) ==
               VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR, "select ROTATE_90 enabled");
    check_cond(wsi_prerot_select(VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR, all_rot, 1) ==
               VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR, "select ROTATE_180 enabled");
    check_cond(wsi_prerot_select(VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR, all_rot, 1) ==
               VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR, "select ROTATE_270 enabled");
    check_cond(wsi_prerot_select(VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR, all_rot, 0) ==
               VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, "select ROTATE_90 disabled falls back to IDENTITY");
    check_cond(wsi_prerot_select(VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_BIT_KHR, all_rot, 1) ==
               VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, "select MIRROR falls back to IDENTITY");
}

int main(void) {
    test_corners_and_scissor();
    test_select_transform();
    printf("nvk_wsi_prerot_test: %s (%d checks, %d fail)\n",
           g_fail ? "FAILED" : "PASS", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
