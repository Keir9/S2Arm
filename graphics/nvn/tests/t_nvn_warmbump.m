// 预热插队（nvn_mtl.m warm_urgent_index / warm_bump / warm_pick，11-06 卡顿线异度3 冷装读档：场景管线排在清单末尾、第一帧干等 2714 ms）：直接包含生产 nvn_mtl.m。
// 清单 6 条 R 行（顶点|片元）：0 a|x、1 b|y、2 c|z、3 c|z、4 d|w、5 e|v。期望按规则手写：
//   ① 什么都不插：按清单顺序 0 1 2 3 4 5，之后 -1
//   ② 先插 c|z → 先领 2 3，再顺序 0；此时再插 c|z 不重复入队（已领）；插 e|v → 下一个领 5；之后顺序 1 4，顺序路走到 5 时跳过（已领），然后 -1
//   ③ 插一对清单里没有的、或片元为空的 → 不改顺序；收尾（warm_urgent_end）后再插 → 不入队
@class WarmTask; static void open_task(WarmTask *t);
#define OPEN_PREFIX_TASK open_task
#include "../gfx/nvn/nvn_mtl.m"
static _Atomic int g_ot_n, g_ot_us, g_ot_hot = -1;
static void open_task(WarmTask *t) { (void)t; atomic_fetch_add(&g_ot_n, 1); if (atomic_load(&g_ot_us)) usleep((useconds_t)atomic_load(&g_ot_us)); }
int dm_thermal_now(void) { return atomic_load(&g_ot_hot); }
static int open_go(int n, int us, int hot, int64_t avail) {   // 跑一轮前段，等结束，→ 编了几条（停因在 g_open_why）
    atomic_store(&g_ot_n, 0); atomic_store(&g_ot_us, us); atomic_store(&g_ot_hot, hot); atomic_store(&g_mem_avail_fake, avail);
    atomic_store(&g_open_state, 1); atomic_store(&g_open_next, 0); atomic_store(&g_open_why, 0);
    NSMutableArray *a = [NSMutableArray array]; for (int i = 0; i < n; i++) [a addObject:[WarmTask new]];
    open_prefix_run(a); for (int i = 0; i < 4000 && atomic_load(&g_open_state) != 2; i++) usleep(1000);
    return atomic_load(&g_ot_n);
}
static int bad;
static void ck(int ok, const char *what) { printf("%s %s\n", ok ? "  ✓" : "  ✗", what); if (!ok) bad++; }
static NSArray<WarmTask *> *mk(void) {
    const char *p[6][2] = {{"a", "x"}, {"b", "y"}, {"c", "z"}, {"c", "z"}, {"d", "w"}, {"e", "v"}};
    NSMutableArray *a = [NSMutableArray array];
    for (int i = 0; i < 6; i++) { WarmTask *t = [WarmTask new]; t->kind = 1; t->vkey = @(p[i][0]); t->fkey = @(p[i][1]); [a addObject:t]; }
    return a;
}
static NSString *seq(_Atomic long *next, int k) { NSMutableArray *o = [NSMutableArray array]; for (int i = 0; i < k; i++) [o addObject:@(warm_pick(next, 6))]; return [o componentsJoinedByString:@" "]; }
int main(void) {
    @autoreleasepool {
        // 开局前段取行：S 行占数据行的名额但不取；行数到 rows 停；管线到 WARM_OPEN_PIPES 停
        { NSArray *r = open_prefix_rows("# open-prefix 4\nS\tk\t0\nR\ta\n# x\nC\tb\nM\tc\nR\td\n", 4);
          ck(r.count == 3 && [r[0] hasPrefix:@"R"] && [r[2] hasPrefix:@"M"], "开局前段：4 个数据行（S R C M）取 3 条，第 5 行不取");
          NSMutableString *m = [NSMutableString string]; for (int i = 0; i < 600; i++) [m appendFormat:@"R\t%d\n", i];
          // 工人循环的停条件：每条撤掉都会红（120 秒用改短的上限代）。20 条、每条 1 ms
          ck(open_go(20, 1000, 1, -1) == 20 && atomic_load(&g_open_why) == WARM_OPEN_GO, "前段：热 1、没有内存上限 → 20 条全编");
          ck(open_go(20, 1000, 2, -1) == 0 && atomic_load(&g_open_why) == WARM_OPEN_HOT, "前段：热 2 → 一条不编，记热");
          ck(open_go(20, 1000, 0, (1 << 30) - 1) == 0 && atomic_load(&g_open_why) == WARM_OPEN_MEM, "前段：余量差 1 字节到 1 GB → 一条不编，记内存");
          ck(open_go(20, 1000, 0, (int64_t)2 << 30) == 20, "前段：余量 2 GB → 全编");
          g_open_wall = 30000000ull; int w_ = open_go(200, 10000, 0, -1); g_open_wall = WARM_OPEN_WALL_NS;
          ck(w_ > 0 && w_ < 20 && atomic_load(&g_open_why) == WARM_OPEN_WALL, "前段：30 ms 上限、每条 10 ms → 编几条就停，记墙钟");
          // 起局延迟：300 ms，100 ms 时一条没动，之后全编；到点时清单在跑 → 一条不编
          atomic_store(&g_ot_n, 0); atomic_store(&g_ot_us, 0); atomic_store(&g_open_next, 0); atomic_store(&g_open_why, 0); atomic_store(&g_open_state, 1); g_open_delay = 300000000ull;
          NSMutableArray *ta = [NSMutableArray array]; for (int i = 0; i < 5; i++) [ta addObject:[WarmTask new]];
          open_prefix_arm(ta); usleep(100000); int early = atomic_load(&g_ot_n); usleep(500000);
          ck(early == 0 && atomic_load(&g_ot_n) == 5, "前段：300 ms 延迟 → 100 ms 时 0 条，之后 5 条");
          atomic_store(&g_ot_n, 0); atomic_store(&g_open_next, 0); atomic_store(&g_open_state, 1); atomic_store(&g_warm_running, 1); g_open_delay = 1000000ull; open_prefix_arm(ta); usleep(200000);
          ck(atomic_load(&g_ot_n) == 0 && atomic_load(&g_open_state) == 2, "前段：到点时预热清单在跑 → 不开"); atomic_store(&g_warm_running, 0);
          ck(WARM_OPEN_DELAY_NS == 30000000000ull && WARM_OPEN_WALL_NS == 120000000000ull && WARM_OPEN_PIPES == 500, "前段：缺省 30 秒、120 秒、500 条");
          ck(open_prefix_rows(m.UTF8String, 1000).count == 500 && open_prefix_rows(m.UTF8String, 0).count == 0, "开局前段：600 条管线取 500；没有标记取 0"); }
        _Atomic long next = 0; warm_urgent_index(mk());
        ck([seq(&next, 7) isEqualToString:@"0 1 2 3 4 5 -1"], "① 不插队：按清单顺序，领完回 -1");

        next = 0; warm_urgent_index(mk());
        warm_bump("c", "z");
        NSString *s1 = seq(&next, 3);
        warm_bump("c", "z");   // 2 3 已领：不重复入队
        warm_bump("e", "v");
        NSString *s2 = seq(&next, 4);
        printf("    ② 实际：%s | %s\n", s1.UTF8String, s2.UTF8String);
        ck([s1 isEqualToString:@"2 3 0"], "② 插 c|z：先领 2 3，再顺序 0");
        ck([s2 isEqualToString:@"5 1 4 -1"], "② 再插 c|z 不重复；插 e|v 先领 5；顺序路跳过已领的 5，领完回 -1");
        ck(atomic_load(&g_wu_bumped) == 3 && atomic_load(&g_wu_taken) == 3, "② 计数：插队 3 行、由急件领走 3 行");

        next = 0; warm_urgent_index(mk());
        warm_bump("q", "q"); warm_bump("a", NULL);
        ck([seq(&next, 2) isEqualToString:@"0 1"], "③ 清单里没有的对、片元为空的对：不改顺序");
        warm_urgent_end(); warm_bump("e", "v");
        ck([seq(&next, 1) isEqualToString:@"2"], "③ 收尾后再插不入队");

        // ④ 首遇让路：提交线程在等首遇管线（g_fu_waiting）时工人不领新行，等完放行；计一次让路
        next = 0; warm_urgent_index(mk());
        atomic_store(&g_fu_waiting, 1);
        __block _Atomic long got = -9; dispatch_semaphore_t done = dispatch_semaphore_create(0);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{ atomic_store(&got, warm_pick(&next, 6)); dispatch_semaphore_signal(done); });
        // 原先睡 100 ms 再看「没领」、判让路累计 ≥ 90 ms：负载高时工人 100 ms 内还没走到领行，之后不让路直接领、让路 0 次而假红。
        //   现在等工人真正进入让路（生产只读计数 g_fu_yield_in = 1，兜底 30 秒）：此刻它没领就是在让路（确定，不靠时间窗）
        for (int i = 0; i < 3000 && atomic_load(&g_fu_yield_in) == 0 && atomic_load(&got) == -9; i++) usleep(10000);
        ck(atomic_load(&g_fu_yield_in) == 1 && atomic_load(&got) == -9, "④ 首遇在等：工人进入让路、没领新行");
        atomic_store(&g_fu_waiting, 0);
        ck(!dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC)) && atomic_load(&got) == 0, "④ 首遇等完：工人放行，领第 0 行");
        ck(atomic_load(&g_fu_yield_n) == 1 && atomic_load(&g_fu_yield_ns) > 0, "④ 计数：让路 1 次、累计 > 0");
    }
    printf(bad ? "✗ t_nvn_warmbump：%d 项不通\n" : "✓ t_nvn_warmbump：9 项全过\n", bad);
    return bad ? 1 : 0;
}
