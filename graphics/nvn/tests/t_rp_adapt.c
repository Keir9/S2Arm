// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 自适应中途交段（nvk_split_adapt 墙钟门限 ms + nvk_split_adapt_draws 笔数下限，均跨提交累计、切点重置）宿主单测。
// 虚拟钟（S2A_RP_EXEC_TEST_CLOCK）：替身每笔绘制 +1ms，墙钟门限可在流中间/跨提交手算触发。
// 红行标记：RED A1-nocut / A2-cut / A3-drawgate / A4-cutpos。变异负对照见 rp_adapt_mutation_test.py。
// 注意 harness 的 stream 是 4096 字节栈缓冲：每条流 ≤ 4 通道 × 10 笔。
#define main replay_other_tests_main
#include "t_nvn_replay.c"
#undef main

uint64_t rp_adapt_clk = 1000000000ull;   // 替身每笔绘制 +1ms
uint64_t s2a_rp_test_clock_ns(void) { return rp_adapt_clk; }

static void fill(stream *s, tex_t *rt, int npass, int draws_per_pass) {
    const tex_t *cs[1] = {rt};
    for (int p = 0; p < npass; p++) {
        put_set_rt_n(s, cs, 1, NULL);
        for (int d = 0; d < draws_per_pass; d++) q_draw(s);
    }
    end(s);
}

// nsub 次小提交（各 4 通道 × 10 笔 = 40 笔 / 40ms 虚拟墙钟）；返回段数（g_begins 增量）
static int run_submits(int nsub, tex_t *rt) {
    int b0 = g_main_commits;
    for (int i = 0; i < nsub; i++) {
        stream s = {0};
        q_env(&s);
        fill(&s, rt, 4, 10);
        nvn_be_sub_begin();
        nvn_be_exec(s.b);
        nvn_be_sub_commit();
        fake_complete(NVN_GPU_DONE_OK);
#ifdef S2A_RP_ADAPT_TRACE
        printf("TRACE sub commits=%d begins=%d\n", g_main_commits, g_begins);
#endif
    }
    return g_main_commits - b0;
}

int main(int argc, char **av) {
    const char *mode = argc > 1 ? av[1] : "nocut";
    pass_fresh();
    tex_t rt = mk_tex(86001, 0, NVN_FORMAT_RGBA8, 64, 64, 1, 0);
    nvn_be_tex_init(&rt);
    if (!strcmp(mode, "nocut")) { g_flag_split_adapt = 1000000; g_flag_split_adapt_lat = 0; }   // 大门限：不切（积压门关，让墙钟变异看得见）
    else if (!strcmp(mode, "cut")) { g_flag_split_adapt = 1; g_flag_split_adapt_draws = 100; g_flag_split_adapt_lat = 0; }   // 墙钟+笔数门过、积压门关：切一段
    else if (!strcmp(mode, "latgate")) { g_flag_split_adapt = 1; g_flag_split_adapt_draws = 100; g_flag_split_adapt_lat = 1000000; }   // 积压门抬高：不切
    else if (!strcmp(mode, "drawgate")) { g_flag_split_adapt = 1; g_flag_split_adapt_draws = 100000; g_flag_split_adapt_lat = 0; }   // 笔数下限抬高：不切（积压门关）
    else { printf("RED A0-mode：未知模式 %s\n", mode); return 2; }
    const int segs = run_submits(4, &rt);
    CHECK(segs >= 4 && segs <= 6);
    if (!(segs >= 4 && segs <= 6)) printf("RED A1-range：4 提交段数 %d 越界 [4,6]\n", segs);
    printf("SEGS %s %d\n", mode, segs);
    printf("t_rp_adapt：%d 项检查，%d 项红\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
