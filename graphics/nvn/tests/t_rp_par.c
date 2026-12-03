// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 并行回放第一道门：两条线程 concurrently 回放各自的命令流，绑定/绘制状态必须互不串扰。
// 当前（执行期全局共享）必红 R1-crosstalk；执行期全局 TLS 化后转绿。变异负对照见 rp_par_mutation_test.py。
// 替身后端在 nvn_gpu_draw 里记「调用线程 + 当时 rp_S 槽 0 贴图序号」，主线程用屏障定序：
//   X: set_rt(A) bind A |barrier| draw   Y: set_rt(B) bind B |barrier| draw
// 串行语义下 X 的 draw 必须看到 A、Y 看到 B；共享 rp_S 时 X 会看到 B。
#define main replay_other_tests_main
#include "t_nvn_replay.c"
#undef main
#include <pthread.h>

static tex_t par_ta, par_tb;
static pthread_barrier_t g_bar1, g_bar2;
static uint64_t g_seen_x, g_seen_y;   // 各自 draw 时替身记下的槽 0 贴图字
extern __thread uint64_t rp_par_last_draw_tex;

static void *thr_x(void *arg) {
    (void)arg;
    rp_replay_thread_init();
    stream s1 = {0};
    q_env(&s1);
    const tex_t *cs[1] = {&par_ta};
    put_set_rt_n(&s1, cs, 1, NULL);
    g_fprog.nent[1] = 1; g_fprog.ent[1][0].cls = NVN_GPU_RES_TEX_SAMP; g_fprog.ent[1][0].src_kind = NVN_RB_TEX; g_fprog.ent[1][0].src_reg = 5; g_fprog.ent[1][0].src_reg2 = UINT16_MAX;
    g_fprog.dtt[1][0] = NVN_TEXTURE_TARGET_2D + 1;
    p_bind_handles *bh = put(&s1, OP_BIND_TEX, sizeof *bh);
    bh->stage = 1;
    bh->first = 5;
    bh->n = 1;
    bh->h[0] = 7u | 3u << 20;
    end(&s1);
    nvn_be_exec(s1.b);
    pthread_barrier_wait(&g_bar1);
    stream s2 = {0};
    q_draw(&s2);
    end(&s2);
    nvn_be_exec(s2.b);
    g_seen_x = rp_par_last_draw_tex;
    pthread_barrier_wait(&g_bar2);
    return NULL;
}
static void *thr_y(void *arg) {
    (void)arg;
    rp_replay_thread_init();
    pthread_barrier_wait(&g_bar1);
    stream s1 = {0};
    q_env(&s1);
    const tex_t *cs[1] = {&par_tb};
    put_set_rt_n(&s1, cs, 1, NULL);
    g_fprog.nent[1] = 1; g_fprog.ent[1][0].cls = NVN_GPU_RES_TEX_SAMP; g_fprog.ent[1][0].src_kind = NVN_RB_TEX; g_fprog.ent[1][0].src_reg = 5; g_fprog.ent[1][0].src_reg2 = UINT16_MAX;
    g_fprog.dtt[1][0] = NVN_TEXTURE_TARGET_2D + 1;
    p_bind_handles *bh = put(&s1, OP_BIND_TEX, sizeof *bh);
    bh->stage = 1;
    bh->first = 5;
    bh->n = 1;
    bh->h[0] = 8u | 3u << 20;
    end(&s1);
    nvn_be_exec(s1.b);
    stream s2 = {0};
    q_draw(&s2);
    end(&s2);
    nvn_be_exec(s2.b);
    g_seen_y = rp_par_last_draw_tex;
    pthread_barrier_wait(&g_bar2);
    return NULL;
}

int main(void) {
    par_ta = mk_tex(88001, 0, NVN_FORMAT_RGBA8, 64, 64, 1, 0);
    nvn_be_tex_init(&par_ta);
    par_tb = mk_tex(88002, 0, NVN_FORMAT_RGBA8, 64, 64, 1, 0);
    nvn_be_tex_init(&par_tb);
    nvn_be_reg_tex(7, &par_ta, NULL);
    nvn_be_reg_tex(8, &par_tb, NULL);
    samp_par sp;
    memset(&sp, 0, sizeof sp);
    sp.minf = NVN_MIN_FILTER_NEAREST;
    sp.magf = NVN_MAG_FILTER_NEAREST;
    sp.ws = NVN_WRAP_MODE_CLAMP;
    nvn_be_reg_samp(3, &sp);
    pthread_barrier_init(&g_bar1, NULL, 2);
    pthread_barrier_init(&g_bar2, NULL, 2);
    nvn_be_sub_begin();
    pthread_t tx, ty;
    pthread_create(&tx, NULL, thr_x, NULL);
    pthread_create(&ty, NULL, thr_y, NULL);
    pthread_join(tx, NULL);
    pthread_join(ty, NULL);
    nvn_be_sub_commit();
    // 槽 0 贴图字低 20 位是序号：X 应见 88001、Y 应见 88002
    unsigned sx = (unsigned)(g_seen_x & 0xFFFFF), sy = (unsigned)(g_seen_y & 0xFFFFF);
    CHECK((sx & 0xFFFFF) == 7 && (sy & 0xFFFFF) == 8);
    if (!((sx & 0xFFFFF) == 7 && (sy & 0xFFFFF) == 8)) printf("RED R1-crosstalk：并发回放绑定串扰（X 见 %u、Y 见 %u，期望 7/8）\n", sx & 0xFFFFF, sy & 0xFFFFF);
    printf("t_rp_par：%d 项检查，%d 项红\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
