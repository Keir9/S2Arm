// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#define main backend_fixture_main
#define nvn_plat_flag backend_fixture_flag
#include "t_backend_vk.c"
#undef nvn_plat_flag
#undef main

static int pass_prof;
static _Thread_local int count_pass_clock;
static unsigned pass_clock_reads, pass_clock_total;

int nvn_plat_flag(const char *name, int dflt) {
    if (!strcmp(name, "nvk_pass_prof")) return pass_prof;
    return backend_fixture_flag(name, dflt);
}

int __real_clock_gettime(clockid_t clock, struct timespec *ts);
int __wrap_clock_gettime(clockid_t clock, struct timespec *ts) {
    if (count_pass_clock && clock == CLOCK_MONOTONIC) pass_clock_reads++;
    return __real_clock_gettime(clock, ts);
}

// For a 19 x 3 image, mip 2 is 4 x 1. This exercises both rounding down
// the width and clamping the height to one. Every invalid size fits mip 0.
static void check_attachment(uint32_t format, unsigned w, unsigned h) {
    nvn_gpu_err err = {0};
    nvn_gpu_tex tex = NULL;
    nvn_gpu_view view = NULL;
    nvn_gpu_tex_desc td = {
        .d = {.target = NVN_TEXTURE_TARGET_2D, .format = format, .width = 19,
              .height = 3, .depth = 1, .levels = 3},
        .usage = NVN_GPU_TEX_RENDER,
    };
    view_t vd = {.set_levels = 1, .base_level = 2, .nlevels = 1};
    CHECK(OK(nvn_gpu_tex_create(&td, &tex, &err)), "create mip texture: %s", err.why);
    if (!tex) return;
    CHECK(OK(nvn_gpu_view_create(tex, &vd, &view, &err)), "create mip view: %s", err.why);
    if (!view) { nvn_gpu_tex_release(tex); return; }

    nvn_gpu_pass_desc pass = {.w = w, .h = h, .layers = 1, .clear_depth = 0.5f, .clear_stencil = 0x69};
    nvn_gpu_att *att;
    if (format == NVN_FORMAT_RGBA8) {
        pass.ncolor = 1;
        att = &pass.color[0];
        att->clear.f[0] = att->clear.f[3] = 1.0f;
    } else {
        att = format == NVN_FORMAT_DEPTH32F ? &pass.depth : &pass.stencil;
    }
    att->view = view;
    att->load = NVN_GPU_LOAD_CLEAR;
    att->store = NVN_GPU_STORE_STORE;
    nvn_gpu_cmd cmd = begin_cmd();
    const int fits = w == 4 && h == 1;
    if (fits) {   // 先建好帧缓冲，测通道计时，不把帧缓冲新建计时算进来。
        nvn_gpu_pass_begin(cmd, &pass);
        nvn_gpu_pass_end(cmd);
    }
    pass_clock_reads = 0;
    count_pass_clock = 1;
    nvn_gpu_pass_begin(cmd, &pass);
    count_pass_clock = 0;
    const unsigned expected_reads = pass_prof ? (fits ? 6 : 1) : 0;
    CHECK(pass_clock_reads == expected_reads, "pass profile=%d format=%u pass=%ux%u expected clocks=%u got=%u",
          pass_prof, format, w, h, expected_reads, pass_clock_reads);
    pass_clock_total += pass_clock_reads;
    if (fits) {
        nvn_gpu_pass_end(cmd);
        const uint32_t bytes = format == NVN_FORMAT_STENCIL8 ? 4 : 16;
        uint8_t initial[16];
        memset(initial, 0xa5, sizeof initial);
        nvn_gpu_buf readback = make_buf(bytes, NVN_GPU_MEM_SHARED, initial);
        nvn_gpu_copy_tex_buf(cmd, tex, 2, 0, NULL, readback, 0, bytes, bytes);
        nvn_gpu_rc submitted = nvn_gpu_cmd_commit(cmd, 1, NULL, NULL, &err);
        CHECK(OK(submitted), "valid mip pass format=%u: %s", format, err.why);
        if (OK(submitted) && OK(nvn_gpu_fence_wait(1, S2A_TEST_FENCE_NS, &err))) {
            const uint8_t *pixels = buf_cpu(readback);
            const uint8_t rgba[] = {255, 0, 0, 255};
            const float half = 0.5f;
            for (unsigned x = 0; x < 4; x++) {
                int matches;
                if (format == NVN_FORMAT_RGBA8) matches = !memcmp(pixels + 4*x, rgba, 4);
                else if (format == NVN_FORMAT_DEPTH32F) matches = !memcmp(pixels + 4*x, &half, sizeof half);
                else matches = pixels[x] == 0x69;
                CHECK(matches, "mip 2 pixel format=%u x=%u", format, x);
            }
        } else CHECK(0, "valid mip pass did not complete: %s", err.why);
        nvn_gpu_buf_release(readback, NULL, NULL);
    } else {
        // An accepted begin leaves the pass open. Commit then reports E_ORDER
        // and discards it. A rejected begin must retain its earlier E_ARG.
        const nvn_gpu_rc rc = nvn_gpu_cmd_commit(cmd, 1, NULL, NULL, &err);
        CHECK(rc.code == NVN_GPU_E_ARG, "mip 2 format=%u pass=%ux%u expected E_ARG got %d (%s)",
              format, w, h, rc.code, err.why);
    }
    nvn_gpu_view_release(view);
    nvn_gpu_tex_release(tex);
}

int main(void) {
    const char *prof = getenv("S2A_TEST_PASS_PROF");
    pass_prof = prof && atoi(prof) != 0;
    char why[256] = {0};
    if (s2a_vk_device_create(&g_dev, why, sizeof why)) { fprintf(stderr, "%s\n", why); return 2; }
    g_desc = (nvn_gpu_open_desc){.host_device = &g_dev, .app_label = "pass-mip-extent"};
    const uint32_t formats[] = {NVN_FORMAT_RGBA8, NVN_FORMAT_DEPTH32F, NVN_FORMAT_STENCIL8};
    const unsigned sizes[][2] = {{4, 1}, {5, 1}, {4, 2}, {5, 2}};
    for (unsigned f = 0; f < sizeof formats / sizeof formats[0]; f++) {
        for (unsigned s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
            // Sticky failures terminate a session's timeline.
            if (!open_backend()) return 2;
            check_attachment(formats[f], sizes[s][0], sizes[s][1]);
            nvn_gpu_err err = {0};
            CHECK(OK(nvn_gpu_close(5000000000ull, &err)), "close: %s", err.why);
        }
    }
    CHECK(!s2a_vk_device_destroy(&g_dev, 1), "destroy device");
    printf("pass profile=%d cases=12 clocks=%u\n", pass_prof, pass_clock_total);
    printf("pass-mip-extent cases=12 failures=%d\n", g_fail);
    return g_fail ? 1 : 0;
}
