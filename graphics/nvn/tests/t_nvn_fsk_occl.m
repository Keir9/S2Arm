// 首遇跳过不跳「遮挡查询正在计数、重置前还要报告」的绘制（0100F2C0115B6000 全现编开局整局黑：被跳的全在遮挡查询里，游戏读到的样本数偏少、停在标题前）。
// 生产函数 skip_safe / first_skip_ok / zskip_vis_dead 直接调；回放游标 g_exec_next 指向手写的命令（{op, size} + 计数类型），期望按 NVN 语义手写：
//   ① 没在计数：可跳（skip_safe = 1）
//   ② 在计数，下一条是本计数的报告（REPORT_COUNTER SAMPLES_PASSED）：这笔的样本要进结果 → 不可跳（skip_safe = 0，first_skip_ok = 0 且记「an occlusion query counts it」）
//   ③ 在计数，下一条是本计数的重置（RESET_COUNTER SAMPLES_PASSED）：结果不读 → 可跳
//   ④ 在计数，先遇到别的计数类型（时间戳报告）再遇到样本数报告：不可跳（只认样本数那条）
//   ⑤ 在计数，看不到后面（游标空）：按要紧算，不可跳
// 旧代码：②④⑤ 的 skip_safe 为 1（红），①③ 绿
#include "../gfx/nvn/nvn_mtl.m"

static unsigned checks, failures;
#define CHECK(c, ...) do { checks++; int ok = !!(c); failures += !ok; printf("%s ", ok ? "PASS" : "FAIL"); printf(__VA_ARGS__); putchar('\n'); fflush(stdout); } while (0)
static uint64_t buf[16];
static uint8_t *put(uint8_t *p, uint32_t op, uint64_t type) { op_hdr h = {op, 16}; memcpy(p, &h, sizeof h); memcpy(p + 8, &type, 8); return p + 16; }

int main(void) { @autoreleasepool {
    memset(&R, 0, sizeof R);   // 没有渲染目标：skip_safe 只剩着色器写存储与遮挡查询两条
    g_vis_counting = 0; g_exec_next = NULL;
    CHECK(skip_safe(nil, nil) == 1, "① 没在计数：可跳（skip_safe %d）", skip_safe(nil, nil));

    g_vis_counting = 1; uint8_t *p = (uint8_t *)buf; put(p, OP_REPORT_COUNTER, NVN_COUNTER_TYPE_SAMPLES_PASSED); g_exec_next = p;
    CHECK(skip_safe(nil, nil) == 0, "② 在计数、下一条是样本数报告：不可跳（skip_safe %d）", skip_safe(nil, nil));
    uint64_t before = g_fsk_no[4]; pso_key k; memset(&k, 0, sizeof k);
    int fs_ok = first_skip_ok(&k, nil, nil);
    CHECK(fs_ok == 0 && (!first_skip_on() || g_fsk_no[4] == before + 1), "② first_skip_ok 不跳（%d），原因记「an occlusion query counts it」（%llu → %llu）", fs_ok,
          (unsigned long long)before, (unsigned long long)g_fsk_no[4]);

    put(p, OP_RESET_COUNTER, NVN_COUNTER_TYPE_SAMPLES_PASSED); g_exec_next = p;
    CHECK(skip_safe(nil, nil) == 1, "③ 在计数、下一条是样本数重置：可跳（skip_safe %d）", skip_safe(nil, nil));

    uint8_t *q = put(p, OP_REPORT_COUNTER, NVN_COUNTER_TYPE_TIMESTAMP); put(q, OP_REPORT_COUNTER, NVN_COUNTER_TYPE_SAMPLES_PASSED); g_exec_next = p;
    CHECK(skip_safe(nil, nil) == 0, "④ 先时间戳报告、后样本数报告：不可跳（skip_safe %d）", skip_safe(nil, nil));

    g_exec_next = NULL;
    CHECK(skip_safe(nil, nil) == 0, "⑤ 在计数、看不到后面：不可跳（skip_safe %d）", skip_safe(nil, nil));
    g_vis_counting = 0;
}
    printf("%s t_nvn_fsk_occl：%u 项，%u 项不符\n", failures ? "✗" : "✓", checks, failures);
    return failures ? 1 : 0;
}
