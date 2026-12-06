// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#define main backend_fixture_main
#include "t_backend_vk.c"
#undef main

enum { W = 8, H = 8 };
enum reader { VERTEX_SHADER, INDIRECT, FRAGMENT_SHADER, TRANSFER };

static nvn_gpu_pipe make_pass_storage_pipe(const char *dir, const char *vs_name, const char *fs_name,
                                           int has_color, nvn_gpu_stage stage, unsigned access) {
    const nvn_gpu_layout_ent entry = {
        .cls = NVN_GPU_RES_SSBO, .count = 1, .access = access, .stages = 1u << stage,
    };
    const nvn_gpu_layout layout = {.nent = 1, .ent = &entry};
    nvn_gpu_shader vs = NULL, fs = NULL;
    void *vsm = NULL, *fsm = NULL;
    const int loaded = load_shader_pair(dir, vs_name, fs_name,
                                        access && stage == NVN_GPU_SH_VS ? &layout : NULL,
                                        access && stage == NVN_GPU_SH_FS ? &layout : NULL,
                                        &vs, &fs, &vsm, &fsm);
    free(vsm);
    free(fsm);
    CHECK(loaded, "load pass-storage shaders %s + %s", vs_name, fs_name);
    nvn_gpu_pipe pipe = NULL;
    if (loaded) {
        nvn_gpu_pipe_desc pd = {
            .st = {[NVN_GPU_SH_VS].sh = vs, [NVN_GPU_SH_FS].sh = fs},
            .cfmt = {has_color ? NVN_FORMAT_RGBA8 : 0},
            .chmask.mask = has_color ? 0xf : 0,
            .color.logic_op = NVN_LOGIC_OP_COPY,
            .poly.mode = NVN_POLYGON_MODE_FILL,
            .samples = 1, .prim = NVN_DRAW_PRIMITIVE_TRIANGLES,
        };
        nvn_gpu_err err = {0};
        CHECK(OK(nvn_gpu_pipe_get(&pd, NVN_GPU_PIPE_SYNC, &pipe, &err)), "pass-storage pipe: %s", err.why);
    }
    if (vs) nvn_gpu_shader_release(vs);
    if (fs) nvn_gpu_shader_release(fs);
    return pipe;
}

static unsigned run_pass_storage(const char *dir, enum reader reader) {
    const int copy = reader == TRANSFER;
    const nvn_gpu_stage stage = reader == VERTEX_SHADER ? NVN_GPU_SH_VS : NVN_GPU_SH_FS;
    nvn_gpu_pipe producer = make_pass_storage_pipe(dir, "fullscreen.vert", "pass_store_write.frag",
                                                   0, NVN_GPU_SH_FS, NVN_GPU_ACC_W);
    nvn_gpu_pipe consumer = copy ? NULL : make_pass_storage_pipe(
        dir, reader == VERTEX_SHADER ? "pass_store_read.vert" : "fullscreen.vert",
        reader == FRAGMENT_SHADER ? "pass_store_read.frag" : "solid_green.frag",
        1, stage, reader == INDIRECT ? 0 : NVN_GPU_ACC_R);
    if (!producer || (!copy && !consumer)) return 1;

    const VkDrawIndirectCommand initial = {0};
    const VkDrawIndirectCommand expected = {3, 1, 0, 0};
    nvn_gpu_buf storage = make_buf(sizeof initial, NVN_GPU_MEM_SHARED, &initial);
    nvn_gpu_buf readback = make_buf(copy ? sizeof expected : W * H * 4, NVN_GPU_MEM_SHARED, NULL);
    nvn_gpu_tex tex = copy ? NULL : make_tex(W, H, NVN_FORMAT_RGBA8, NVN_GPU_TEX_RENDER);
    nvn_gpu_view view = copy ? NULL : make_view(tex);
    if (!storage || !readback || (!copy && !view)) return 1;

    nvn_gpu_cmd cmd = begin_cmd();
    const nvn_gpu_pass_desc no_attachments = {.w = 1, .h = 1, .layers = 1};
    const nvn_gpu_binding binding = {.cls = NVN_GPU_RES_SSBO, .u.b = {.buf = storage, .len = sizeof initial}};
    nvn_gpu_draw_args draw = {.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .count = 3, .instances = 1};
    nvn_gpu_pass_begin(cmd, &no_attachments);
    nvn_gpu_set_pipe(cmd, producer);
    nvn_gpu_bind(cmd, NVN_GPU_SH_FS, &binding, 1);
    nvn_gpu_draw(cmd, &draw);
    nvn_gpu_pass_end(cmd);

    if (copy) {
        nvn_gpu_copy_buf(cmd, storage, 0, readback, 0, sizeof expected);
    } else {
        nvn_gpu_pass_desc target = {.w = W, .h = H, .layers = 1, .ncolor = 1};
        target.color[0].view = view;
        target.color[0].load = NVN_GPU_LOAD_CLEAR;
        target.color[0].store = NVN_GPU_STORE_STORE;
        nvn_gpu_pass_begin(cmd, &target);
        nvn_gpu_set_pipe(cmd, consumer);
        nvn_gpu_bind(cmd, NVN_GPU_SH_FS, NULL, 0);
        if (reader == INDIRECT) draw.ind = storage;
        else nvn_gpu_bind(cmd, stage, &binding, 1);
        nvn_gpu_draw(cmd, &draw);
        nvn_gpu_pass_end(cmd);
        nvn_gpu_copy_tex_buf(cmd, tex, 0, 0, NULL, readback, 0, W * 4, W * H * 4);
    }
    nvn_gpu_err err = {0};
    CHECK(OK(nvn_gpu_cmd_commit(cmd, 1, on_done, NULL, &err)), "pass-storage commit: %s", err.why);
    wait_done(1);
    CHECK(g_done[0].code == NVN_GPU_OK, "pass-storage completion: %d", g_done[0].code);

    unsigned bad = 0;
    const uint8_t *data = buf_cpu(readback);
    const uint8_t green[4] = {0, 255, 0, 255};
    if (copy) bad = memcmp(data, &expected, sizeof expected) != 0;
    else for (unsigned i = 0; i < W * H; i++) bad += memcmp(data + i * 4, green, sizeof green) != 0;
    if (view) nvn_gpu_view_release(view);
    if (tex) nvn_gpu_tex_release(tex);
    nvn_gpu_buf_release(readback, NULL, NULL);
    nvn_gpu_buf_release(storage, NULL, NULL);
    return bad;
}

int main(int argc, char **argv) {
    static const char *const names[] = {"vs", "indirect", "fs", "copy"};
    if (argc != 3) return 2;
    enum reader reader = VERTEX_SHADER;
    while (reader <= TRANSFER && strcmp(argv[2], names[reader])) reader++;
    if (reader > TRANSFER) return 2;

    char why[256] = {0};
    if (s2a_vk_device_create(&g_dev, why, sizeof why)) {
        fprintf(stderr, "device: %s\n", why);
        return 2;
    }
    g_desc = (nvn_gpu_open_desc){.host_device = &g_dev, .app_label = "pass-storage"};
    if (!open_backend()) return 2;
    const unsigned bad = run_pass_storage(argv[1], reader);
    nvn_gpu_err err = {0};
    CHECK(OK(nvn_gpu_close(5000000000ull, &err)), "close: %s", err.why);
    CHECK(!s2a_vk_device_destroy(&g_dev, 1), "destroy device");
    printf("pass-storage %s bad=%u/%u failures=%d\n", names[reader], bad, reader == TRANSFER ? 1 : W * H, g_fail);
    return bad || g_fail ? 1 : 0;
}
