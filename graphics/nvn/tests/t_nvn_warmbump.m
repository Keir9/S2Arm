// 预热插队（nvn_mtl.m warm_urgent_index / warm_bump / warm_pick，11-06 卡顿线异度3 冷装读档：场景管线排在清单末尾、第一帧干等 2714 ms）：直接包含生产 nvn_mtl.m。
// 清单 6 条 R 行（顶点|片元）：0 a|x、1 b|y、2 c|z、3 c|z、4 d|w、5 e|v。期望按规则手写：
//   ① 什么都不插：按清单顺序 0 1 2 3 4 5，之后 -1
//   ② 先插 c|z → 先领 2 3，再顺序 0；此时再插 c|z 不重复入队（已领）；插 e|v → 下一个领 5；之后顺序 1 4，顺序路走到 5 时跳过（已领），然后 -1
//   ③ 插一对清单里没有的、或片元为空的 → 不改顺序；收尾（warm_urgent_end）后再插 → 不入队
#include "../gfx/nvn/nvn_mtl.m"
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
        // ⑤ 云端种子按需表：第一帧之前登记的只排着、不起道；第一帧之后的下一次提交（cloud_od_tick）起满 2 条道；急件第一帧之前就起道。
        //   道起来后停在首遇让路里（g_fu_waiting = 1），测试先把栈领空再放行，道看到没有行就退，不真编
        { unsetenv("DM_PSO_BG_THREADS"); atomic_store(&g_cur_frame, 0); atomic_store(&g_fu_waiting, 1); atomic_store(&g_cd_loaded, 1);
          uint64_t keys[3] = {warm_od_hash("a_b", "x_b"), warm_od_hash("b_b", "y_b"), warm_od_hash("c_b", "z_b")}; warm_od_build(&g_cd, keys, 3);
          { NSMutableArray *ts = [NSMutableArray array]; for (int i = 0; i < 3; i++) { WarmTask *t = [WarmTask new]; t->kind = 0; t->key = @"none"; [ts addObject:t]; } g_cd_tasks = ts; }
          cloud_od_push("a_b", "x_b", 0); cloud_od_tick();
          ck(atomic_load(&g_cd_pend) == 1 && atomic_load(&g_cd_workers) == 0, "⑤ 第一帧之前登记：排着、不起道");
          cloud_od_bump("b_b", "y_b");
          ck(atomic_load(&g_cd_workers) == 2 && atomic_load(&g_cd_urgent) == 1, "⑤ 绘制用到（急件）：第一帧之前也起 2 条道");
          os_unfair_lock_lock(&g_cd_lock); long r0 = warm_od_take(&g_cd, 0), r1 = warm_od_take(&g_cd, 0); os_unfair_lock_unlock(&g_cd_lock);
          ck(r0 == 1 && r1 == -1, "⑤ 第一帧之前只领得到急件那行");
          atomic_store(&g_fu_waiting, 0); for (int i = 0; i < 3000 && atomic_load(&g_cd_workers); i++) usleep(10000);
          ck(atomic_load(&g_cd_workers) == 0 && atomic_load(&g_cd_pend) == 1, "⑤ 没有急件：道退掉，普通行还排着");
          atomic_store(&g_fu_waiting, 1); atomic_store(&g_cur_frame, 1); cloud_od_tick();
          ck(atomic_load(&g_cd_workers) == 2, "⑤ 第一帧之后的下一次提交：起 2 条道");
          os_unfair_lock_lock(&g_cd_lock); long r2 = warm_od_take(&g_cd, 1); os_unfair_lock_unlock(&g_cd_lock);
          atomic_store(&g_fu_waiting, 0); for (int i = 0; i < 3000 && atomic_load(&g_cd_workers); i++) usleep(10000);
          ck(r2 == 0 && atomic_load(&g_cd_pend) == 0 && atomic_load(&g_cd_workers) == 0, "⑤ 领到登记的那行；没登记的 c|z 不排，道退净"); }
        // ⑥ 计算行：登记 / 派发按「计算键 + 固定串」找行，和同名顶点对互不命中；派发用到的是急件
        { warm_od_free(&g_cd); uint64_t keys[3] = {warm_od_hash("k_b", CLOUD_OD_CS), warm_od_hash("k_b", NULL), warm_od_hash("m_b", CLOUD_OD_CS)}; warm_od_build(&g_cd, keys, 3);
          atomic_store(&g_cur_frame, 0); atomic_store(&g_fu_waiting, 1); atomic_store(&g_cd_pend, 0);
          cloud_od_push("k_b", CLOUD_OD_CS, 0);
          os_unfair_lock_lock(&g_cd_lock); long a = warm_od_take(&g_cd, 1), b = warm_od_take(&g_cd, 1); os_unfair_lock_unlock(&g_cd_lock);
          ck(a == 0 && b == -1, "⑥ 登记计算程序 k：只排计算行 0，不动同名顶点对那行");
          cloud_od_bump("m_b", CLOUD_OD_CS); os_unfair_lock_lock(&g_cd_lock); long c = warm_od_take(&g_cd, 0); os_unfair_lock_unlock(&g_cd_lock);
          ck(c == 2, "⑥ 派发用到 m：急件领到它的计算行");
          atomic_store(&g_fu_waiting, 0); for (int i = 0; i < 3000 && atomic_load(&g_cd_workers); i++) usleep(10000); }
    }
    printf(bad ? "✗ t_nvn_warmbump：%d 项不通\n" : "✓ t_nvn_warmbump：17 项全过\n", bad);
    return bad ? 1 : 0;
}
