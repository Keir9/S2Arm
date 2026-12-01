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
    //   本局游戏只登记了 A、C 两对（k = 2 对 → 4 行）：整张后台预热 0 行（表里不建），按需交出 4 行（0、1、4、5）；
    //   同一对再登记一次 → 0 行（每行只交一次）；登记一对表里没有的 E → 0 行；不是管线行的 8、9 永远不交
    { const uint64_t A = warm_od_hash("va", "fa"), B = warm_od_hash("vb", "fb"), C = warm_od_hash("vc", NULL), D = warm_od_hash("vd", "fd"), E = warm_od_hash("ve", "fe");
      uint64_t keys[10] = {A, A, B, B, C, C, D, D, 0, 0}; warm_od o; memset(&o, 0, sizeof o);
      CHECK(warm_od_build(&o, keys, 10) == 0 && o.n == 8 && o.rows == 10, "按需表：10 行里 8 行进表（实得 %ld）", o.n);
      long out[16], n1 = warm_od_bump(&o, A, out, 16);
      CHECK(n1 == 2 && out[0] == 0 && out[1] == 1, "登记 A：交出行 0、1（实得 %ld 行）", n1);
      long n2 = warm_od_bump(&o, C, out, 16);
      CHECK(n2 == 2 && out[0] == 4 && out[1] == 5, "登记 C（片元空）：交出行 4、5（实得 %ld 行）", n2);
      CHECK(warm_od_bump(&o, A, out, 16) == 0, "A 再登记一次：0 行（每行只交一次）");
      CHECK(warm_od_bump(&o, E, out, 16) == 0, "登记表里没有的 E：0 行");
      long claimed = 0; for (long i = 0; i < o.rows; i++) claimed += o.claimed[i];
      CHECK(claimed == 4 && !o.claimed[2] && !o.claimed[3] && !o.claimed[6] && !o.claimed[7] && !o.claimed[8] && !o.claimed[9], "本局 N = 10 行、碰到 2 对：共交出 4 行，B、D 与非管线行都没建（实得 %ld）", claimed);
      CHECK(warm_od_hash("va", "fa") != warm_od_hash("vaf", "a") && warm_od_hash("v", NULL) == warm_od_hash("v", ""), "指纹：分隔符分得开、片元空与空串同");
      warm_od_free(&o); }
    // 开局前段：标记只认第一个数据行之前的注释；N 夹到 [0, 1000]。停因先热（≥ 2）、再内存（< 1 GB）、最后墙钟（120 s）；30 s 的起点不在这里
    { CHECK(warm_open_marker("# a\n# open-prefix 700\nR\tx\n") == 700, "标记 700");
      CHECK(warm_open_marker("# open-prefix 5000\n") == 1000 && warm_open_marker("# open-prefix -3\n") == 0, "夹到 1000 / 0");
      CHECK(warm_open_marker("# a\nR\tx\n# open-prefix 700\n") == 0 && warm_open_marker("R\tx\n") == 0 && warm_open_marker("") == 0 && warm_open_marker(NULL) == 0, "数据行之后的不算 / 没有 = 0");
      CHECK(warm_open_why(S(1), 1, 1, 1ull << 30, WARM_OPEN_WALL_NS) == WARM_OPEN_GO, "热 1、余量正好 1 GB：继续");
      CHECK(warm_open_why(S(1), 2, 1, 8ull << 30, WARM_OPEN_WALL_NS) == WARM_OPEN_HOT, "热 2：停");
      CHECK(warm_open_why(S(1), -1, 0, 0, WARM_OPEN_WALL_NS) == WARM_OPEN_GO, "不知道热状态、没有内存上限：继续");
      CHECK(warm_open_why(S(1), 0, 1, (1ull << 30) - 1, WARM_OPEN_WALL_NS) == WARM_OPEN_MEM, "余量差 1 字节到 1 GB：停");
      CHECK(warm_open_why(S(120), 0, 0, 0, WARM_OPEN_WALL_NS) == WARM_OPEN_WALL && warm_open_why(S(119.9), 0, 0, 0, WARM_OPEN_WALL_NS) == WARM_OPEN_GO, "墙钟 120 s 停、119.9 s 继续");
      CHECK(warm_open_why(S(120), 2, 1, 0, WARM_OPEN_WALL_NS) == WARM_OPEN_HOT, "同时到：记热"); }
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
