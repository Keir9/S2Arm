// 贴图登记表的无锁读（rp_res.c rp_tex_snap_by_id，开关 nvk_treg_lockfree）：
//   ① 单线程：开 / 关两档对同一串登记 / 注销 / 扩容读到的快照逐字节相同；
//   ② 两线程：写线程不停登记（快照每个字都由同一个数推出）、注销、扩容，读线程开着无锁读不停读，读到的快照必须自洽（不撕裂），
//      且没登记的号读不到；用例本身在 TSan / ASan 下各跑一遍（tests/treg_lockfree_test.sh）。
// 编译与链接同 t_nvn_replay（重命名它的 main 与开关替身后 include）。
#define main replay_main
#define nvn_plat_flag base_plat_flag
#include "t_nvn_replay.c"
#undef main
#undef nvn_plat_flag
#include <pthread.h>
#include <stdatomic.h>
static int g_lf;
int nvn_plat_flag(const char *n, int d) { return !strcmp(n, "nvk_treg_lockfree") ? g_lf : base_plat_flag(n, d); }
extern uint64_t s2a_treg_lf_hits, s2a_treg_lf_retries;

static void fill(tex_t *t, view_t *v, uint32_t k) {   // 快照每个字都由 k 推出：读到的任何两个字不一致 = 撕裂
    uint32_t *w = (uint32_t *)(void *)t; for (size_t i = 0; i < sizeof *t / 4; i++) w[i] = k * 2654435761u + (uint32_t)i;
    uint32_t *x = (uint32_t *)(void *)v; for (size_t i = 0; i < sizeof *v / 4; i++) x[i] = k * 40503u + (uint32_t)i;
}
static int check(const tex_t *t, const view_t *v) {   // 1 = 自洽
    const uint32_t *w = (const uint32_t *)(const void *)t;   // 每块内相邻字之差为 1
    for (size_t i = 1; i < sizeof *t / 4; i++) if (w[i] - w[i - 1] != 1) return 0;
    const uint32_t *x = (const uint32_t *)(const void *)v;
    for (size_t i = 1; i < sizeof *v / 4; i++) if (x[i] - x[i - 1] != 1) return 0;
    // 两块属于同一次登记：由 t 第 0 字解出 k（2654435761 在 2^32 下可逆）再核 v 第 0 字
    const uint32_t inv = 244002641u;   // 2654435761 的模 2^32 逆元
    const uint32_t kk = w[0] * inv;
    return x[0] == kk * 40503u;
}
static atomic_int g_stop, g_maxid = 3000; static atomic_long g_reads, g_torn, g_ghost;
enum { NID = 16 };   // 读写都挤在少数几个号上：撕裂只在写到一半时读到才看得见，号少才撞得上
static atomic_int g_live[NID];   // 写线程最后一次对这个号的动作：1 = 登记着
static void *writer(void *u) {
    (void)u; uint32_t s = 12345, k = 1;
    while (!atomic_load(&g_stop)) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        const int id = (int)(s % NID);
        if ((s & 0x3ff) == 0 && atomic_load(&g_maxid) < 80000) {   // 一路扩容：登记越来越大的号，表要换好几次地址
            const int gid = atomic_fetch_add(&g_maxid, 1100) + 1100; tex_t t; view_t v; fill(&t, &v, k++); nvn_be_reg_tex(gid, &t, &v); continue; }
        if (s & 0x100000) { tex_t t; view_t v; fill(&t, &v, k++); atomic_store(&g_live[id], 1); nvn_be_reg_tex(id, &t, &v); }
        else { nvn_be_unreg_tex_range(id, 1); atomic_store(&g_live[id], 0); }
    }
    return NULL;
}
static void *reader(void *u) {
    (void)u; uint32_t s = 777;
    while (!atomic_load(&g_stop)) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        const int id = (s & 1) ? (int)(s % (NID + 200)) - 100 : (int)(s % (unsigned)(atomic_load(&g_maxid) + 2000));   // 也读负号、没扩到的号、一路扩出来的大号
        tex_t t; view_t v; int hv = 0;
        if (rp_tex_snap_by_id(id, &t, &v, &hv)) { if (!hv || !check(&t, &v)) atomic_fetch_add(&g_torn, 1); if (id < 0) atomic_fetch_add(&g_ghost, 1); }
        atomic_fetch_add(&g_reads, 1);
    }
    return NULL;
}
int main(void) {
    int fails = 0;
    // ① 单线程两档对比
    for (int pass = 0; pass < 2; pass++) {
        pass_fresh(); g_lf = pass; uint32_t s = 99; uint64_t h = 1469598103934665603ull;
        for (int i = 0; i < 20000; i++) {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            const int id = (int)(s % 5000);
            if (s & 1) { tex_t t; view_t v; fill(&t, &v, s); nvn_be_reg_tex(id, &t, (s & 2) ? &v : NULL); } else nvn_be_unreg_tex_range(id, (int)(s >> 28));
            tex_t t; view_t v; int hv = 0; memset(&t, 0, sizeof t); memset(&v, 0, sizeof v);
            const int ok = rp_tex_snap_by_id((int)((s >> 8) % 5200) - 50, &t, &v, &hv);
            const uint8_t *b = (const uint8_t *)&t; h = (h ^ (uint64_t)ok) * 1099511628211ull;
            if (ok) { for (size_t q = 0; q < sizeof t; q++) h = (h ^ b[q]) * 1099511628211ull; b = (const uint8_t *)&v; for (size_t q = 0; q < sizeof v; q++) h = (h ^ b[q]) * 1099511628211ull; h = (h ^ (uint64_t)hv) * 1099511628211ull; }
        }
        static uint64_t h0; if (!pass) h0 = h; else if (h != h0) { printf("红：单线程开 / 关两档读到的不同\n"); fails++; }
        if (pass && !s2a_treg_lf_hits) { printf("红：开着却一次都没走无锁读\n"); fails++; }
    }
    // ② 两线程
    pass_fresh(); g_lf = 1; s2a_treg_lf_hits = s2a_treg_lf_retries = 0;
    pthread_t w, r; pthread_create(&w, NULL, writer, NULL); pthread_create(&r, NULL, reader, NULL);
    struct timespec d = {1, 500000000}; nanosleep(&d, NULL); atomic_store(&g_stop, 1); pthread_join(w, NULL); pthread_join(r, NULL);
    printf("两线程：读 %ld 次，无锁读成 %llu、退回持锁 %llu；撕裂 %ld、读到越界号 %ld\n", atomic_load(&g_reads), (unsigned long long)s2a_treg_lf_hits,
           (unsigned long long)s2a_treg_lf_retries, atomic_load(&g_torn), atomic_load(&g_ghost));
    if (atomic_load(&g_torn) || atomic_load(&g_ghost)) fails++;
    if (s2a_treg_lf_hits < 1000) { printf("红：无锁读走得太少\n"); fails++; }
    pass_fresh();
    printf("t_treg_lockfree：%d 红\n", fails);
    printf("%s t_treg_lockfree：%s\n", fails ? "✗" : "✓", fails ? "有不通" : "全过");
    return fails != 0;
}
