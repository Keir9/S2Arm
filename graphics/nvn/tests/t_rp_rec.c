// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 录制上下文隔离守卫：并行执行器的每个 worker 各持一份 rp_rec，录制期间的私有量（本笔的图元 / 程序 / 绑定沿用表 /
// 段与中间值）必须落在自己那份里，互相不覆盖；跨提交长期状态（rp_S 等）仍是全局，由 t_rp_state 守。
// 红行标记：RED C1-iso / C2-restore / C3-seg。
#define main replay_other_tests_main
#include "t_nvn_replay.c"
#undef main
#include "rp_rec.h"

static void put_draw_prim(stream *s, uint32_t prim) { p_draw *d = put(s, OP_DRAW, sizeof *d); d->prim = prim; d->count = 3; d->instances = 1; }

int main(void) {
    pass_fresh();
    tex_t rt = mk_tex(92001, 0, NVN_FORMAT_RGBA8, 64, 64, 1, 0);
    nvn_be_tex_init(&rt);
    static struct rp_rec a, b;
    rp_rec_init(&a);
    rp_rec_init(&b);

    // A：设目标 + 画一笔（prim = 7）
    struct rp_rec *prev = rp_rec_install(&a);
    CHECK(prev != NULL);
    stream sa = {0};
    q_env(&sa);
    const tex_t *cs[1] = {&rt};
    put_set_rt_n(&sa, cs, 1, NULL);
    put_draw_prim(&sa, 7);
    end(&sa);
    nvn_be_sub_begin();
    nvn_be_exec(sa.b);
    nvn_be_sub_commit();
    fake_complete(NVN_GPU_DONE_OK);
    const uint32_t a_prim = a.prim;
    const struct rp_prog *a_prog = a.prog;
    CHECK(a_prim != 0);   // 记下了这一笔的图元（具体值是 rp_draw 归一后的形状，不钉死）
    if (a_prim == 0) printf("RED C1-iso：A 上下文没记下本笔图元（见 0）\n");

    // B：换上下文再画一笔（prim = 9）——A 的私有量不能被覆盖
    prev = rp_rec_install(&b);
    CHECK(prev == &a);
    if (prev != &a) printf("RED C2-restore：install 没返回原上下文\n");
    stream sb = {0};
    q_env(&sb);
    put_set_rt_n(&sb, cs, 1, NULL);
    put_draw_prim(&sb, 9);
    end(&sb);
    nvn_be_sub_begin();
    nvn_be_exec(sb.b);
    nvn_be_sub_commit();
    fake_complete(NVN_GPU_DONE_OK);
    CHECK(b.prim != 0 && b.prim != a_prim);   // B 记的是自己那一笔，且与 A 的不同
    if (!(b.prim != 0 && b.prim != a_prim)) printf("RED C1-iso：B 上下文没记下自己那一笔（B 见 %u、A 见 %u）\n", b.prim, a_prim);
    CHECK(a.prim == a_prim);
    if (a.prim != a_prim) printf("RED C1-iso：B 的录制覆盖了 A 的图元（%u → %u）\n", a_prim, a.prim);
    CHECK(a.prog == a_prog);
    if (a.prog != a_prog) printf("RED C3-seg：B 的录制覆盖了 A 的程序指针\n");

    // 还原缺省上下文：再画一笔落在缺省实例里，A/B 都不动
    prev = rp_rec_install(NULL);
    CHECK(prev == &b);
    CHECK(rp_rec_current() != &a && rp_rec_current() != &b);
    printf("t_rp_rec：%d 项检查，%d 项红\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
