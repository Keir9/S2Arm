// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 真实回放 DrawTexture、通道规划与 Vulkan 后端。观察实际 VkRenderPass 的载存动作，
// 再按 NVN 语义独立计算整面读回。neg = 撤掉 DrawTexture 能力位，旧的未接路径应逐像素报红。
#define nvn_plat_flag backend_fixture_flag
#define main backend_fixture_main
#include "t_backend_vk.c"
#undef main
#undef nvn_plat_flag
#include "rp_exec.h"
#include "rp_res.h"
#include "rp_state.h"
#include "nvn_tex.h"

enum { TW = 16, TH = 16, SW = 4, SH = 4 };
static int g_neg, g_enabled, g_expect_elision, g_origin_ll, g_sig;
static nvn_gpu_cmd g_c;
static tex_t g_rt, g_src;
static uint8_t g_storage[65536];
static pool_t g_pool;

int rp_tm_on;
static uint64_t g_perf[RP_PERF_N];
int nvn_plat_flag(const char *name, int dflt) {
    if (!strcmp(name, "nvk_first_color_load")) return g_enabled;
    return backend_fixture_flag(name, dflt);
}
uint64_t rp_frame(void) { return 0; }
uint64_t rp_seg_serial(void) { return 1; }
uint64_t rp_sub_serial(void) { return 1; }
int rp_origin_lower_left(void) { return g_origin_ll; }
int rp_occl_want(void) { return 0; }
void rp_occl_pass_opened(int declared) { CHECK(!declared, "unexpected occlusion"); }
void rp_occl_pass_closed(void) {}
void rp_occl_draw(nvn_gpu_cmd c) { (void)c; }
void rp_occl_pause(nvn_gpu_cmd c) { (void)c; }
int rp_buf_gpu_pending(uint64_t addr, uint64_t size) { (void)addr; (void)size; return 0; }
void rp_perf_add(int index, uint64_t value) { g_perf[index] += value; }
nvn_gpu_cmd rp_xfer_cmd(uint64_t *last_sub) {
    *last_sub = rp_sub_serial();
    return g_c;
}

void __real_nvn_gpu_caps_get(nvn_gpu_caps *out);
void __wrap_nvn_gpu_caps_get(nvn_gpu_caps *out) {
    __real_nvn_gpu_caps_get(out);
    if (g_neg) out->caps &= ~(uint32_t)NVN_GPU_CAP_DRAW_TEX;
}

// 记 Vulkan 真创建的渲染通道，按 begin 引用的句柄核对（兼容只用于造管线的通道与缓存复用）。
static struct { VkRenderPass pass; VkAttachmentDescription color; } g_passes[32];
static unsigned g_npasses, g_begun;
static VkAttachmentDescription g_color;
static pthread_mutex_t g_pass_mu = PTHREAD_MUTEX_INITIALIZER;
static PFN_vkCmdBeginRenderPass g_begin;
extern __typeof__(vkCreateRenderPass) __real_vkCreateRenderPass;
extern __typeof__(vkGetDeviceProcAddr) __real_vkGetDeviceProcAddr;
VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkCreateRenderPass(VkDevice dev, const VkRenderPassCreateInfo *info,
                                                        const VkAllocationCallbacks *alloc, VkRenderPass *pass) {
    VkResult result = __real_vkCreateRenderPass(dev, info, alloc, pass);
    if (result == VK_SUCCESS && info->attachmentCount) {
        pthread_mutex_lock(&g_pass_mu);
        unsigned i = 0;
        while (i < g_npasses && g_passes[i].pass != *pass) i++;
        CHECK(i < sizeof g_passes / sizeof g_passes[0], "VkRenderPass capture overflow");
        if (i < sizeof g_passes / sizeof g_passes[0]) {
            if (i == g_npasses) g_npasses++;
            g_passes[i].pass = *pass;
            g_passes[i].color = info->pAttachments[0];
        }
        pthread_mutex_unlock(&g_pass_mu);
    }
    return result;
}
static VKAPI_ATTR void VKAPI_CALL observed_begin(VkCommandBuffer cmd, const VkRenderPassBeginInfo *info,
                                                VkSubpassContents contents) {
    pthread_mutex_lock(&g_pass_mu);
    unsigned i = 0;
    while (i < g_npasses && g_passes[i].pass != info->renderPass) i++;
    CHECK(i < g_npasses, "VkRenderPass begin used an uncaptured handle");
    if (i < g_npasses) g_color = g_passes[i].color;
    g_begun++;
    pthread_mutex_unlock(&g_pass_mu);
    g_begin(cmd, info, contents);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL __wrap_vkGetDeviceProcAddr(VkDevice dev, const char *name) {
    PFN_vkVoidFunction fn = __real_vkGetDeviceProcAddr(dev, name);
    if (fn && !strcmp(name, "vkCmdBeginRenderPass")) {
        g_begin = (PFN_vkCmdBeginRenderPass)fn;
        return (PFN_vkVoidFunction)observed_begin;
    }
    return fn;
}

static tex_t guest_texture(uint64_t serial, uint32_t w, uint32_t h, size_t offset) {
    tex_t t = {.d = {.target = NVN_TEXTURE_TARGET_2D, .format = NVN_FORMAT_RGBA8,
                     .width = w, .height = h, .depth = 1, .levels = 1},
               .serial = serial, .pool = &g_pool, .off = offset, .mem = g_storage + offset};
    nvn_tex_layout(&t.d, &t.L);
    CHECK(t.L.size && t.L.size <= sizeof g_storage - offset, "guest texture extent");
    memset(t.mem, 0x79, t.L.size);
    return t;
}

static const uint8_t BG[4] = {16, 32, 48, 255};
static void texel(int i, int j, uint8_t o[4]) { o[0] = (uint8_t)(40 + 60 * i); o[1] = (uint8_t)(40 + 60 * j); o[2] = 200; o[3] = 255; }

// 一个用例：目的矩形端点、源矩形端点、裁剪（w = 0 不设）、写掩码、混合（ONE + ONE 加法）、窗口原点
struct dt_case { const char *name; float d[4], s[4]; int32_t sc[4]; unsigned mask; int add_blend, origin_ll, full_overwrite, discard; };

// 期望：手算，不经被测实现
static void expect_px(const struct dt_case *k, int x, int y, uint8_t out[4]) {
    memcpy(out, BG, 4);
    if (k->discard) {
        if (x >= TW / 2) memcpy(out, (const uint8_t[]){0, 255, 0, 255}, 4);
        return;
    }
    float dx0 = fminf(k->d[0], k->d[2]), dx1 = fmaxf(k->d[0], k->d[2]), dy0 = fminf(k->d[1], k->d[3]), dy1 = fmaxf(k->d[1], k->d[3]);
    float cx = x + 0.5f, cy = y + 0.5f;
    if (cx < dx0 || cx >= dx1 || cy < dy0 || cy >= dy1) return;
    if (k->sc[2] && (x < k->sc[0] || x >= k->sc[0] + k->sc[2] || y < k->sc[1] || y >= k->sc[1] + k->sc[3])) return;
    float fx = (cx - dx0) / (dx1 - dx0), fy = (cy - dy0) / (dy1 - dy0);   // 0..1，左→右、行号小→大
    if (k->d[2] < k->d[0]) fx = 1 - fx;                  // 目的反向：源 u 反着走
    if (k->origin_ll) fy = 1 - fy;                       // 原点在左下：v0 在行号大的一边
    if (k->d[3] < k->d[1]) fy = 1 - fy;
    float u = k->s[0] + fx * (k->s[2] - k->s[0]), v = k->s[1] + fy * (k->s[3] - k->s[1]);   // 源像素坐标
    uint8_t t[4]; texel((int)floorf(u), (int)floorf(v), t);
    for (int ch = 0; ch < 4; ch++) {
        if (!(k->mask >> ch & 1)) continue;
        int val = k->add_blend ? BG[ch] + t[ch] : t[ch];
        out[ch] = (uint8_t)(val > 255 ? 255 : val);
    }
}

static int run_case(const struct dt_case *k, nvn_gpu_pipe discard_pipe, nvn_gpu_buf vertices) {
    nvn_gpu_err e = {0}; int bad = 0;
    nvn_gpu_buf rb = make_buf(TW * TH * 4, NVN_GPU_MEM_SHARED, NULL);
    g_c = begin_cmd(); g_origin_ll = k->origin_ll;
    g_begun = 0;
    memset(g_perf, 0, sizeof g_perf);
    nvn_gpu_view rt_view = rp_view_for(&g_rt, NULL, g_c);
    CHECK(rt_view != NULL, "%s target view", k->name);
    nvn_gpu_tex rt_tex = nvn_gpu_view_texture(rt_view);
    float bg[4] = {BG[0] / 255.0f, BG[1] / 255.0f, BG[2] / 255.0f, 1};
    nvn_gpu_clear_view(g_c, rt_view, bg, NULL, 0);
    rp_tex_mark_gpu_written(&g_rt);
    rp_state_reset();
    rp_pass_set_rt(g_c, &(p_set_rt){.n = 1, .color = {&g_rt}});
    rp_S.chmask.mask = k->mask; rp_S.color.logic_op = NVN_LOGIC_OP_COPY;
    if (k->add_blend) {
        rp_S.color.blend_en = 1;
        rp_S.blend[0].src_rgb = rp_S.blend[0].dst_rgb = rp_S.blend[0].src_a = rp_S.blend[0].dst_a = NVN_BLEND_FUNC_ONE;
        rp_S.blend[0].eq_rgb = rp_S.blend[0].eq_a = NVN_BLEND_EQUATION_ADD;
    }
    if (k->sc[2]) { rp_R.has_sc = 1; rp_R.sc.x = k->sc[0]; rp_R.sc.y = k->sc[1]; rp_R.sc.w = k->sc[2]; rp_R.sc.h = k->sc[3]; }
    p_draw_tex o; memset(&o, 0, sizeof o); o.handle = 7 | 3ull << 20;
    memcpy(o.dst, k->d, sizeof o.dst); memcpy(o.src, k->s, sizeof o.src);
    if (k->discard) {
        // 普通游戏绘制即使几何全覆盖，也不能从顶点或视口推断片元不 discard。
        nvn_gpu_dyn dyn;
        full_dyn(&dyn);
        rp_pass_prepare_draw(g_c, 0xf);
        CHECK(rp_pass_begin(g_c), "discard pass begin");
        nvn_gpu_set_pipe(g_c, discard_pipe);
        nvn_gpu_set_dyn(g_c, &dyn);
        nvn_gpu_set_vbuf(g_c, 0, vertices, 0);
        nvn_gpu_draw(g_c, &(nvn_gpu_draw_args){.prim = 4, .count = 3, .instances = 1});
        rp_pass_note_draw(0);
    } else {
        rp_op_draw_tex(g_c, &o, &o);
    }
    rp_pass_end(g_c);
    nvn_gpu_copy_tex_buf(g_c, rt_tex, 0, 0, NULL, rb, 0, TW * 4, TW * TH * 4);
    nvn_gpu_rc r = nvn_gpu_cmd_commit(g_c, (uint64_t)++g_sig, on_done, NULL, &e);
    CHECK(OK(r), "%s commit：%d %s", k->name, r.code, e.why);
    r = nvn_gpu_fence_wait((uint64_t)g_sig, 5000000000ull, &e);
    CHECK(OK(r), "%s wait：%d %s", k->name, r.code, e.why);
    const int drawn = !g_neg || k->discard;
    const VkAttachmentLoadOp expected_load = g_expect_elision && k->full_overwrite ?
        VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD;
    CHECK(g_begun == (unsigned)drawn, "%s VkRenderPass count=%u expected=%d", k->name, g_begun, drawn);
    if (drawn) {
        CHECK(g_color.loadOp == expected_load, "%s Vk loadOp=%u expected=%u", k->name, g_color.loadOp, expected_load);
        CHECK(g_color.storeOp == VK_ATTACHMENT_STORE_OP_STORE, "%s Vk storeOp=%u", k->name, g_color.storeOp);
    }
    const int no_coverage = g_enabled && drawn && !k->discard &&
                            !k->full_overwrite && k->mask == 0xf && !k->add_blend;
    CHECK(g_perf[RP_PERF_FIRST_LOAD_COVERAGE] == (unsigned)no_coverage, "%s coverage total", k->name);
    const uint8_t *px = buf_cpu(rb);
    for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) {
        uint8_t want[4]; expect_px(k, x, y, want); const uint8_t *q = px + (y * TW + x) * 4;
        if (memcmp(q, want, 4)) {
            if (bad++ < 3) printf("  %s (%d,%d) = %u,%u,%u,%u 期望 %u,%u,%u,%u\n", k->name, x, y, q[0], q[1], q[2], q[3], want[0], want[1], want[2], want[3]);
        }
    }
    printf("case %s: pixel-failures=%d\n", k->name, bad);
    nvn_gpu_buf_release(rb, NULL, NULL);
    return bad;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    g_neg = !strcmp(argv[1], "neg");
    g_expect_elision = strcmp(argv[1], "off") != 0;
    g_enabled = g_expect_elision && strcmp(argv[1], "withdraw") != 0;
    char why[256] = {0};
    if (s2a_vk_device_create(&g_dev, why, sizeof why)) { printf("device failed: %s\n", why); return 2; }
    printf("device: %s (%s)\n", g_dev.properties.deviceName, g_dev.driver_name);
    memset(&g_desc, 0, sizeof g_desc); g_desc.host_device = &g_dev; g_desc.app_label = "nvn-replay-draw-tex-test";
    if (!open_backend()) return 1;
    nvn_gpu_caps cp; __real_nvn_gpu_caps_get(&cp);
    CHECK(cp.caps & NVN_GPU_CAP_DRAW_TEX, "Vulkan 后端没置 NVN_GPU_CAP_DRAW_TEX");
    g_pool = (pool_t){.mem = g_storage, .size = sizeof g_storage, .flags = NVN_MEMORY_POOL_FLAGS_CPU_CACHED};
    g_rt = guest_texture(1, TW, TH, 0);
    g_src = guest_texture(2, SW, SH, sizeof g_storage / 2);
    nvn_be_set_tex_pool_n(16);
    nvn_be_reg_tex(7, &g_src, NULL);
    samp_par sp = {0};
    sp.minf = NVN_MIN_FILTER_NEAREST; sp.magf = NVN_MAG_FILTER_NEAREST;
    sp.ws = sp.wt = sp.wr = NVN_WRAP_MODE_CLAMP_TO_EDGE; sp.lod_max = 1000;
    nvn_be_reg_samp(3, &sp);
    nvn_gpu_err e = {0};
    uint8_t texels[SW * SH * 4];
    for (int j = 0; j < SH; j++) for (int i = 0; i < SW; i++) texel(i, j, texels + (j * SW + i) * 4);
    nvn_gpu_buf up = make_buf(sizeof texels, NVN_GPU_MEM_SHARED, texels);
    g_c = begin_cmd();
    nvn_gpu_tex src = rp_tex_resolve(&g_src, g_c);
    CHECK(src != NULL, "resolve source");
    nvn_gpu_copy_buf_tex(g_c, up, 0, SW * 4, sizeof texels, src, 0, 0, NULL);
    rp_tex_mark_gpu_written(&g_src);
    nvn_gpu_rc r = nvn_gpu_cmd_commit(g_c, (uint64_t)++g_sig, on_done, NULL, &e);
    CHECK(OK(r), "upload commit：%d %s", r.code, e.why);
    CHECK(OK(nvn_gpu_fence_wait((uint64_t)g_sig, 5000000000ull, &e)), "upload wait：%s", e.why);

    nvn_gpu_shader vs = NULL, fs = NULL;
    void *vsm = NULL, *fsm = NULL;
    if (!load_shader_pair(argv[2], "tri3.vert", "draw_tex_discard.frag", NULL, NULL, &vs, &fs, &vsm, &fsm)) return 2;
    nvn_gpu_pipe_desc pd;
    fill_gpipe_desc(&pd, vs, fs, 0);
    nvn_gpu_pipe discard_pipe = NULL;
    CHECK(OK(nvn_gpu_pipe_get(&pd, NVN_GPU_PIPE_SYNC, &discard_pipe, &e)), "discard pipe: %s", e.why);
    const float triangle[3][4] = {{-1, -1, 0, 1}, {3, -1, 0, 1}, {-1, 3, 0, 1}};
    nvn_gpu_buf vertices = make_buf(sizeof triangle, NVN_GPU_MEM_SHARED, triangle);

    static const struct dt_case cases[] = {
        {"upper_left",   {2, 2, 10, 10}, {0, 0, 4, 4}, {0}, 0xf, 0, 0, 0, 0},
        {"lower_left",   {2, 2, 10, 10}, {0, 0, 4, 4}, {0}, 0xf, 0, 1, 0, 0},
        {"mirror_x",     {13, 1, 5, 9},  {0, 0, 4, 4}, {0}, 0xf, 0, 0, 0, 0},
        {"sub_src",      {0, 4, 12, 16}, {1, 1, 4, 3}, {0}, 0xf, 0, 0, 0, 0},
        {"scissor",      {0, 0, 16, 16}, {0, 0, 4, 4}, {3, 5, 7, 6}, 0xf, 0, 0, 0, 0},
        {"write_mask",   {0, 0, 16, 16}, {0, 0, 4, 4}, {0}, 0x5, 0, 0, 0, 0},
        {"blend_add",    {0, 0, 16, 16}, {0, 0, 4, 4}, {0}, 0xf, 1, 0, 0, 0},
        {"full",         {0, 0, 16, 16}, {0, 0, 4, 4}, {0}, 0xf, 0, 0, 1, 0},
        {"full_flipped", {16, 16, 0, 0}, {0, 0, 4, 4}, {0, 0, 16, 16}, 0xf, 0, 1, 1, 0},
        {.name = "discard", .discard = 1},
    };
    unsigned total = 0;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        total += run_case(&cases[i], discard_pipe, vertices);
    const uint64_t unimpl_op = nvn_unimpl_count("op", "OP_DRAW_TEX");
    printf("draw-tex %s: cases=%zu pixel-failures=%u unimpl-op=%llu\n", argv[1], sizeof cases / sizeof cases[0],
           total, (unsigned long long)unimpl_op);
    if (g_neg) CHECK(total > 0 && unimpl_op == 9 && nvn_unimpl_kinds() == 1, "撤能力位负对照");
    else CHECK(total == 0 && !nvn_unimpl_kinds(), "逐像素比对与记账");
    rp_pass_reset();
    rp_res_reset();
    nvn_gpu_buf_release(up, NULL, NULL);
    nvn_gpu_buf_release(vertices, NULL, NULL);
    nvn_gpu_shader_release(vs); nvn_gpu_shader_release(fs); free(vsm); free(fsm);
    CHECK(OK(nvn_gpu_close(5000000000ull, &e)), "close：%d %s", e.rc.code, e.why);
    s2a_vk_device_destroy(&g_dev, 1);
    printf("%s replay DRAW_TEX %s: failures=%d\n", g_fail ? "FAIL" : "PASS", argv[1], g_fail);
    return g_fail ? 1 : 0;
}
