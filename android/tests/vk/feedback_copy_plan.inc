// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Included in the fixture's backend translation unit. The private snapshot image
// never escapes to guest code. Use real images as sources and destinations here
// to exercise RAW/WAR hazards that guest descriptors cannot construct.
static void test_clear_ds(struct nvn_gpu_cmd_s *c, struct nvn_gpu_tex_s *t, float depth, uint32_t stencil) {
    full_barrier(c);
    for (uint32_t mip = 0; mip < 2; mip++) {
        VkClearDepthStencilValue value = {depth + .0625f * mip, stencil + mip};
        VkImageSubresourceRange range = {t->aspect, mip, 1, 0, 1};
        vkCmdClearDepthStencilImage(c->cb, t->image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
    }
}
int feedback_test_copy_plan(nvn_gpu_cmd c, nvn_gpu_tex images[5], nvn_gpu_buf result) {
    struct nvn_gpu_view_s ranges[5] = {0};
    for (unsigned i = 0; i < 5; i++) {
        ranges[i].tex = images[i];
        ranges[i].aspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        ranges[i].levels = 2;
        ranges[i].layers = 1;
        test_clear_ds(c, images[i], .125f * (i+1), 0x10 * (i+1));
    }
    // A->B, C->D can share; E->B conflicts with the first copy of that run.
    // B->D reads the previous destination; A->B writes the previous source.
    // A->C shares the source. Split before the final A->D to record a clear.
    static const unsigned pairs[][2] = {{0,1},{2,3},{4,1},{1,3},{0,1},{0,2},{0,3}};
    struct feedback_copy plan[7] = {0};
    for (unsigned i = 0; i < 7; i++) {
        plan[i].source = &ranges[pairs[i][0]];
        plan[i].snap = images[pairs[i][1]];
        plan[i].next = i+1 < 7 ? &plan[i+1] : NULL;
    }
    if (!feedback_record_copies(c, plan, &plan[6])) return 0;
    test_clear_ds(c, images[0], .75f, 0xa0);
    if (!feedback_record_copies(c, &plan[6], NULL)) return 0;
    for (unsigned i = 0; i < 3; i++) {
        struct nvn_gpu_tex_s *t = images[i+1];
        VkBufferImageCopy read[4] = {0};
        for (unsigned mip = 0; mip < 2; mip++) {
            unsigned width = 4 >> mip;
            for (unsigned a = 0; a < 2; a++) {
                VkBufferImageCopy *r = &read[2*mip + a];
                r->bufferOffset = 128*i + 80*mip + a*4*width*width;
                r->imageSubresource = (VkImageSubresourceLayers){a ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT, mip, 0, 1};
                r->imageExtent = (VkExtent3D){width, width, 1};
            }
        }
        vkCmdCopyImageToBuffer(c->cb, t->image, VK_IMAGE_LAYOUT_GENERAL, result->buffer, 4, read);
    }
    full_barrier(c);
    return 1;
}
