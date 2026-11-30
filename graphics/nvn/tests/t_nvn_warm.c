// 管线预热进度的纯逻辑（graphics/nvn/gfx/nvn/nvn_warm.h）：加载页何时交还宿主、速率滑动窗口、云端种子按需表。纯 C，不要 GPU。期望按规则手算，不跑被测实现推：
//   交还：玩家点「先开始玩」最优先；其次 idle ≥ 卡住阈值；最后总时长 ≥ 上限；阈值 / 上限为 0 不生效
//   速率：每 0.1 秒完成 10 行（100 行/秒），第 3 秒、窗口 2 秒 → 窗口内最早样本 t = 1.0 s、完成 100 → (300 − 100) / 2 = 100；
//         间隔不足 0.1 秒的样本不记；空环 0；窗口里没有样本（只在 0 秒有一个、完成 0，5 秒时完成 50）→ 用它：50 / 5 = 10
#include "nvn_warm.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("✗ "); printf(__VA_ARGS__); putchar('\n'); } } while (0)
#define S(x) ((uint64_t)((x) * 1e9))
int main(void) {
    // 云端种子按需建（warm_od，期望按规则手算）：表 N = 10 行，行 0–7 是 4 对着色器的管线行（每对 2 行：A A B B C C D D），行 8、9 不是管线行（键 0）。
    //   登记 = 进普通栈（后进先出，同一对先领行号小的），绘制用到 = 急件（先于普通，把普通栈里还没领的也提上来）；每行只领一次，没登记的 D 一行都不领
    { const uint64_t A = warm_od_hash("va", "fa"), B = warm_od_hash("vb", "fb"), C = warm_od_hash("vc", NULL), D = warm_od_hash("vd", "fd"), E = warm_od_hash("ve", "fe");
      uint64_t keys[10] = {A, A, B, B, C, C, D, D, 0, 0}; warm_od o; memset(&o, 0, sizeof o);
      CHECK(warm_od_build(&o, keys, 10) == 0 && o.n == 8 && o.rows == 10, "按需表：10 行里 8 行进表（实得 %ld）", o.n);
      CHECK(warm_od_take(&o, 1) == -1 && !warm_od_pending(&o), "什么都没登记：领不到");
      CHECK(warm_od_push(&o, A, 0) == 2 && warm_od_push(&o, C, 0) == 2, "登记 A、C：各排 2 行");
      CHECK(warm_od_push(&o, A, 0) == 0 && warm_od_push(&o, E, 0) == 0, "A 再登记、表里没有的 E：0 行");
      CHECK(warm_od_take(&o, 0) == -1, "第一帧之前只领急件：没有急件就领不到");
      long r = warm_od_take(&o, 1); CHECK(r == 4, "最近登记的先领：C 的第一行 4（实得 %ld）", r);
      CHECK(warm_od_push(&o, A, 1) == 2 && warm_od_push(&o, C, 1) == 1, "绘制用到 A（2 行提成急件）、C（只剩行 5）");
      long q[6]; for (int i = 0; i < 6; i++) q[i] = warm_od_take(&o, i > 1);
      CHECK(q[0] == 5 && q[1] == 0 && q[2] == 1 && q[3] == -1, "急件后进先出：5、0、1，普通栈里的旧位置不再领（实得 %ld %ld %ld %ld）", q[0], q[1], q[2], q[3]);
      CHECK(warm_od_push(&o, B, 1) == 2 && warm_od_take(&o, 0) == 2 && warm_od_take(&o, 0) == 3 && warm_od_push(&o, B, 0) == 0, "没登记过直接用到的 B：急件领 2、3，之后再登记不重排");
      CHECK(!o.state[6] && !o.state[7] && !o.state[8] && !o.state[9] && !warm_od_pending(&o), "D 与非管线行一行都没领");
      CHECK(warm_od_hash("va", "fa") != warm_od_hash("vaf", "a") && warm_od_hash("v", NULL) == warm_od_hash("v", ""), "指纹：分隔符分得开、片元空与空串同");
      (void)D; warm_od_free(&o); }
    CHECK(warm_hold_why(S(1), S(30), 1, S(600), S(20)) == WARM_WHY_PLAYER, "玩家点了先开始玩：优先于卡住");
    CHECK(warm_hold_why(S(30), S(20), 0, S(600), S(20)) == WARM_WHY_STALL, "20 秒没进展：交还（卡住）");
    CHECK(warm_hold_why(S(30), S(19.9), 0, S(600), S(20)) == WARM_WHY_NONE, "19.9 秒没进展：继续等");
    CHECK(warm_hold_why(S(600), S(1), 0, S(600), S(20)) == WARM_WHY_LIMIT, "600 秒：交还（上限）");
    CHECK(warm_hold_why(S(5000), S(1), 0, 0, S(20)) == WARM_WHY_NONE, "上限 0：不按总时长交还");
    CHECK(warm_hold_why(S(30), S(5000), 0, S(600), 0) == WARM_WHY_NONE, "卡住阈值 0：不按卡住交还");
    warm_ring r; memset(&r, 0, sizeof r);
    CHECK(warm_ring_rate(&r, S(1), 10, WARM_RATE_WIN_NS) == 0, "空环：速率 0");
    for (int k = 0; k <= 30; k++) warm_ring_add(&r, S(k * 0.1), 10 * k);
    warm_ring_add(&r, S(3.05), 999);   // 距上个样本 0.05 秒：不记
    double v = warm_ring_rate(&r, S(3.0), 300, WARM_RATE_WIN_NS);
    CHECK(fabs(v - 100) < 1e-6, "每 0.1 秒 10 行、第 3 秒 2 秒窗口：速率 %.6f（期望 100）", v);
    CHECK(r.n == 31 && r.d[(r.h + WARM_RING_N - 1) % WARM_RING_N] == 300, "间隔不足 0.1 秒的样本不记：31 个样本、最新完成 300（实得 %d 个）", r.n);
    for (int k = 31; k <= 40; k++) warm_ring_add(&r, S(k * 0.1), 10 * k);
    CHECK(r.n == WARM_RING_N && r.t[r.h] == S(0.9), "环满只留最近 %d 个：最老的是 0.9 秒那个", WARM_RING_N);
    warm_ring q; memset(&q, 0, sizeof q); warm_ring_add(&q, S(0), 0);
    v = warm_ring_rate(&q, S(5), 50, WARM_RATE_WIN_NS);
    CHECK(fabs(v - 10) < 1e-6, "窗口里没有样本：用窗口之前最新的（0 秒、0 行）→ %.6f（期望 10）", v);
    printf("%s t_nvn_warm：%d 项，%d 处不符\n", fails ? "✗" : "✓", checks, fails);
    return fails != 0;
}
