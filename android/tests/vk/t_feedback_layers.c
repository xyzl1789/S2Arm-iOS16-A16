// SPDX-License-Identifier: Apache-2.0
// Exercise both production feedback decisions with attachment and sampled view metadata.
#include "../../native/nvn/backend_vulkan.c"

int main(void) {
    static const struct {
        const char *name;
        uint32_t pass_layers, attachment, sample, sample_count, mip;
        int volume, sample3d, overlap;
    } cases[] = {
        {"interior layer", 4,0,2,1,0, 0,0,1},
        {"past end",       4,0,4,1,0, 0,0,0},
        {"below start",    2,3,1,2,0, 0,0,0},
        {"spans start",    2,3,2,2,0, 0,0,1},
        {"one equal",      1,2,2,1,0, 0,0,1},
        {"one distinct",   1,2,3,1,0, 0,0,0},
        {"different mip",  4,0,2,1,1, 0,0,0},
        {"3D slice",       3,2,4,1,0, 1,0,1},
        {"3D past end",    3,2,5,1,0, 1,0,0},
        {"3D whole mip",   1,3,0,1,0, 1,1,1},
        {"3D other mip",   1,3,0,1,1, 1,1,0},
    };
    static struct nvn_gpu_cmd_s cmd;
    int errors = 0;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct nvn_gpu_tex_s tex = {.aspect=VK_IMAGE_ASPECT_COLOR_BIT, .image=(VkImage)(uintptr_t)1,
            .target=cases[i].volume ? NVN_TEXTURE_TARGET_3D : NVN_TEXTURE_TARGET_2D_ARRAY, .depth=8};
        struct nvn_gpu_view_s att = {.tex=&tex, .base_layer=cases[i].volume ? 0 : cases[i].attachment,
            .att_layer=cases[i].attachment, .levels=1, .layers=cases[i].pass_layers};
        struct nvn_gpu_view_s view = {.tex=&tex, .aspect=tex.aspect, .base_layer=cases[i].sample,
            .layers=cases[i].sample_count, .base_level=cases[i].mip, .levels=1,
            .type=cases[i].sample3d ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D_ARRAY};
        cmd.pass_layers = cases[i].pass_layers;
        cmd.pass_desc.ncolor = 1;
        cmd.pass_desc.color[0].view = &att;
        cmd.feedback_read_on = 1;
        uint16_t read_mask = 0;
        int skipped = 0;
        int attached = feedback_attached(&cmd, &view);
        int ok = feedback_add(&cmd, &view, 0, 0, &read_mask, 0, &skipped);
        if (!ok || skipped || attached != cases[i].overlap || read_mask != cases[i].overlap) {
            fprintf(stderr, "FAIL %s: attached=%d read_mask=%u expected=%d\n", cases[i].name,
                    attached, read_mask, cases[i].overlap);
            errors++;
        }
    }
    printf("feedback layer ranges: %zu cases, %d failures\n", sizeof cases / sizeof cases[0], errors);
    return errors != 0;
}

void nvn_plat_log(int level, const char *category, const char *message) {
    (void)level; (void)category; (void)message;
}
