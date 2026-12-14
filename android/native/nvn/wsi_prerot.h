// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Pure-C WSI preTransform selection, 4-direction physical-to-logical coordinate mapping,
// and physical scissor computation shared by backend_vulkan_wsi.inc and host unit tests.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan_core.h>

static inline int wsi_prerot_quarter_turn(VkSurfaceTransformFlagBitsKHR transform) {
    return transform == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ||
           transform == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR;
}

static inline int wsi_prerot_supported(VkSurfaceTransformFlagBitsKHR transform) {
    return transform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ||
           transform == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ||
           wsi_prerot_quarter_turn(transform);
}

static inline VkSurfaceTransformFlagBitsKHR wsi_prerot_select(
    VkSurfaceTransformFlagBitsKHR current, VkSurfaceTransformFlagsKHR supported, int enabled) {
    const int want_prerot = enabled && current && !(current & (current - 1u)) &&
                            wsi_prerot_supported(current) && ((supported & current) != 0);
    if (want_prerot) return current;
    return (supported & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
        ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : current;
}

static inline VkExtent2D wsi_prerot_physical_extent(VkExtent2D logical, VkSurfaceTransformFlagBitsKHR transform) {
    if (wsi_prerot_quarter_turn(transform)) {
        VkExtent2D swapped = {logical.height, logical.width};
        return swapped;
    }
    return logical;
}

// Physical swapchain pixel center (px, py) -> upright logical window coordinate (ox, oy), Y-down.
// Matches easu.frag and wsi_single_pass.frag identically.
static inline void wsi_prerot_frag_to_logical(
    float px, float py, float logical_w, float logical_h,
    VkSurfaceTransformFlagBitsKHR transform, float *ox, float *oy) {
    switch (transform) {
    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
        *ox = py;
        *oy = logical_h - px;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
        *ox = logical_w - px;
        *oy = logical_h - py;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
        *ox = logical_w - py;
        *oy = px;
        break;
    default:
        *ox = px;
        *oy = py;
        break;
    }
}

static inline VkRect2D wsi_prerot_scissor_rect(
    VkExtent2D logical, int32_t dx, int32_t dy, int32_t dw, int32_t dh,
    VkSurfaceTransformFlagBitsKHR transform) {
    const int32_t w = (int32_t)logical.width, h = (int32_t)logical.height;
    switch (transform) {
    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
        return (VkRect2D){{h - dy - dh, dx}, {(uint32_t)dh, (uint32_t)dw}};
    case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
        return (VkRect2D){{w - dx - dw, h - dy - dh}, {(uint32_t)dw, (uint32_t)dh}};
    case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
        return (VkRect2D){{dy, w - dx - dw}, {(uint32_t)dh, (uint32_t)dw}};
    default:
        return (VkRect2D){{dx, dy}, {(uint32_t)dw, (uint32_t)dh}};
    }
}
