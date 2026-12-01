// 管线预热进度（S2Arm 10-30，维护者 批：首次进游戏的加载页界面归真机线，进度接口归画面线）。纯 C，不要 GPU：nvn_mtl.m 接线，graphics/nvn/tests/t_nvn_warm.c 单测。
//   加载页的「什么时候停止等待」归前端（真机 / 原生线，10-30 对齐）：nvn_mtl.m 每 50 ms 调前端实现的 s2a_front_warm_tick(done, total)，返回 1 = 现在进游戏
//   （剩下的转后台）、0 = 继续等；开始时调一次 (0, total)，整张清单编完时必调一次 (total, total)（前端据此记「本包已完整预热」）。没链前端时弱定义返回 −1，
//   用下面的护栏兜底（Mac、单测）。
//   宿主读 s2a_warm_progress（任何线程，读的是原子量和一个小环，O(1)，不碰出图线程）；玩家点「先开始玩」调 s2a_warm_play_now：剩下的清单转后台继续，
//   之后首遇的管线按现有的首遇路径（后台编、编好前这笔绘制跳过，同 #800 B 的近似顶替）。
//   预热缺省编完整张清单（去掉 10-26 的 15 秒硬上限）；护栏：长时间没有进展（DM_PSO_PREPARE_STALL_MS，缺省 20 秒）或总时长超过宽松上限
//   （DM_PSO_PREPARE_MAX_MS，缺省 30 秒；11-22 #502 起只管没有前端的宿主，有加载页前端时只由玩家「先开始玩」或前端的无进展护栏放行；0 = 不设）就交还宿主（剩下的转后台 DM_PSO_BG_THREADS 路 utility）
#pragma once
#include <stdint.h>

typedef struct {
    int phase;       // WARM_*：没有清单 / 加载页（首帧在等）/ 后台继续 / 全部完成
    int why;         // 转后台的原因 WARM_WHY_*（phase 为后台或完成时有意义）
    long total;      // 本款预热清单的行数（管线 / 着色器）
    long done;       // 已完成的行数
    double rate;     // 本机实测速率：最近 WARM_RATE_WIN_NS 内每秒完成几行（窗口内样本不足时按已有样本算，没有样本 0）
    double elapsed;  // 预热开始以来的秒数
} s2a_warm_state;
enum { WARM_NONE, WARM_FRONT, WARM_BG, WARM_DONE };
enum { WARM_WHY_NONE, WARM_WHY_PLAYER, WARM_WHY_STALL, WARM_WHY_LIMIT, WARM_WHY_CONFIG, WARM_WHY_TAIL, WARM_WHY_LATER, WARM_WHY_FRONT };   // FRONT（11-28）：加载页前端放行（原因在它自己的「加载页：不再等预热（…）」行：首装开局那一段到点 / 长时间没进展等），原先一律记成 PLAYER   // LATER（11-27）：之后的启动、前端说本包已完整预热过，首帧前不等（nvn_mtl.m warm_prepare）；TAIL（11-06）：清单都已领走、只剩在编的几条，不再挡首帧（nvn_mtl.m warm_prepare）；CONFIG：DM_PSO_PREPARE=0（11-05 起缺省开、上限 15 s；11-02–11-05 曾缺省不开）一开始就在后台

int s2a_warm_progress(s2a_warm_state *out);   // 1 = 填好；out 为空返回 0
void s2a_warm_cloud_arrived(const char *path);  // ios/cloud_seed.m：云端管线种子写好时调（path = 写下的 pso_cloud.tsv）

// 云端管线种子按需建（11-29 #1842：0.6.11 把全体玩家的并集种子整张交给后台预热，iPad 上一款大型开放世界游戏（01007EF00011E000）8.7 万行 → 后台 2 路编 231 秒、常驻渲染管线 3 万条，
//   进程实占约 5.3 GB（0.6.10 约 3.9 GB）、系统压缩内存翻倍，30% 的 300 帧窗口 p95 超过 100 ms）：云端种子不再进整张预热，只当按程序查的表——
//   游戏登记一对着色器（顶点 + 片元，prog 登记在首次用它绘制之前）时，表里这一对的管线行才交给后台建，每行只建一次；没登记过的一行都不建。
//   这里只放下标：键 = 这一对的 64 位指纹（warm_od_hash），nvn_mtl.m 持 WarmTask 与锁
#include <stdlib.h>
#include <string.h>
typedef struct { uint64_t *key; long *row; long n; uint8_t *claimed; long rows; } warm_od;
static inline uint64_t warm_od_hash(const char *vk, const char *fk) {   // FNV-1a，「顶点键|片元键」
    uint64_t h = 1469598103934665603ull; const char *p;
    for (p = vk ? vk : ""; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ull; }
    h ^= '|'; h *= 1099511628211ull;
    for (p = fk ? fk : ""; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ull; }
    return h;
}
// 建下标：keys[i] = 第 i 行的键（不是管线行的传 0，不进表）。0 = 好，-1 = 内存不够
static inline int warm_od_build(warm_od *o, const uint64_t *keys, long rows) {
    long n = 0; for (long i = 0; i < rows; i++) n += keys[i] != 0;
    o->key = (uint64_t *)malloc((size_t)(n ? n : 1) * sizeof *o->key); o->row = (long *)malloc((size_t)(n ? n : 1) * sizeof *o->row);
    o->claimed = (uint8_t *)calloc((size_t)(rows ? rows : 1), 1); o->n = 0; o->rows = rows;
    if (!o->key || !o->row || !o->claimed) return -1;
    for (long i = 0; i < rows; i++) if (keys[i]) {   // 按键插入排序（同键按行号先后），查用二分
        long j = o->n++;
        while (j > 0 && o->key[j - 1] > keys[i]) { o->key[j] = o->key[j - 1]; o->row[j] = o->row[j - 1]; j--; }
        o->key[j] = keys[i]; o->row[j] = i;
    }
    return 0;
}
// 游戏登记了 key 这一对：表里这一对还没交出去的行记进 out（最多 cap 行）并标成已交，返回条数；没有这一对 / 都交过了返回 0
static inline long warm_od_bump(warm_od *o, uint64_t key, long *out, long cap) {
    if (!o->n || !key) return 0;
    long lo = 0, hi = o->n;
    while (lo < hi) { long m = (lo + hi) / 2; if (o->key[m] < key) lo = m + 1; else hi = m; }
    long got = 0;
    for (long i = lo; i < o->n && o->key[i] == key && got < cap; i++) { long r = o->row[i]; if (!o->claimed[r]) { o->claimed[r] = 1; out[got++] = r; } }
    return got;
}
static inline void warm_od_free(warm_od *o) { free(o->key); free(o->row); free(o->claimed); o->key = NULL; o->row = NULL; o->claimed = NULL; o->n = o->rows = 0; }
// 开局前段（首装后台提前编）：种子文件开头的注释里写一行「# open-prefix N」= 紧接着的前 N 个数据行是按首遇先后的开局前段。没有这行 = 没有前段，什么都不做。
//   只编其中的管线行（R / C / M），最多 WARM_OPEN_PIPES 条；起局 WARM_OPEN_DELAY_NS 后才开，2 路；停因见 warm_open_why（停了本局不再开）
enum { WARM_OPEN_ROWS = 1000, WARM_OPEN_PIPES = 500 };
#define WARM_OPEN_DELAY_NS 30000000000ull
#define WARM_OPEN_WALL_NS 120000000000ull
#define WARM_OPEN_AVAIL_MIN (1ull << 30)
enum { WARM_OPEN_GO, WARM_OPEN_HOT, WARM_OPEN_MEM, WARM_OPEN_WALL };
static inline long warm_open_marker(const char *txt) {   // 行首注释里的 N，夹到 [0, WARM_OPEN_ROWS]；第一个数据行之后的不算
    for (const char *p = txt; p && (*p == '#' || *p == '\n' || *p == '\r'); ) {
        if (!strncmp(p, "# open-prefix ", 14)) { long n = strtol(p + 14, NULL, 10); return n < 0 ? 0 : n > WARM_OPEN_ROWS ? WARM_OPEN_ROWS : n; }
        p = strchr(p, '\n'); if (p) p++;
    }
    return 0;
}
// el = 开编以来；thermal：系统热状态（-1 不知道）；has_avail = 0：本平台没有内存上限（不按内存停）
static inline int warm_open_why(uint64_t el, int thermal, int has_avail, uint64_t avail, uint64_t wall) {
    if (thermal >= 2) return WARM_OPEN_HOT;
    if (has_avail && avail < WARM_OPEN_AVAIL_MIN) return WARM_OPEN_MEM;
    return el >= wall ? WARM_OPEN_WALL : WARM_OPEN_GO;
}
void s2a_warm_play_now(void);                // 玩家点了「先开始玩」：加载页结束，剩下的转后台

// 加载页该不该交还宿主：优先玩家；其次长时间没进展（idle = 距上次完成数变化）；最后总时长。0 = 继续等
static inline int warm_hold_why(uint64_t el_ns, uint64_t idle_ns, int play, uint64_t lim_ns, uint64_t stall_ns) {
    if (play) return WARM_WHY_PLAYER;
    if (stall_ns && idle_ns >= stall_ns) return WARM_WHY_STALL;
    if (lim_ns && el_ns >= lim_ns) return WARM_WHY_LIMIT;
    return WARM_WHY_NONE;
}

// 速率的滑动窗口：每隔 ≥ WARM_RING_GAP_NS 记一个 (时刻, 完成数) 样本，环里留最近 WARM_RING_N 个
#define WARM_RING_N 32
#define WARM_RING_GAP_NS 100000000ull    // 0.1 秒
#define WARM_RATE_WIN_NS 2000000000ull   // 2 秒
typedef struct { uint64_t t[WARM_RING_N]; long d[WARM_RING_N]; int n, h; } warm_ring;   // h：下一个写入位置
static inline void warm_ring_add(warm_ring *r, uint64_t t, long d) {
    if (r->n) { int last = (r->h + WARM_RING_N - 1) % WARM_RING_N; if (t < r->t[last] + WARM_RING_GAP_NS) return; }
    r->t[r->h] = t; r->d[r->h] = d; r->h = (r->h + 1) % WARM_RING_N; if (r->n < WARM_RING_N) r->n++;
}
// now 时刻完成 done 行：取窗口内最早的样本，(done − 它的完成数) / 间隔秒数；窗口里没有样本时用窗口之前最新的那个；没有样本或间隔为 0 返回 0
static inline double warm_ring_rate(const warm_ring *r, uint64_t now, long done, uint64_t win_ns) {
    int best = -1;
    for (int k = 0; k < r->n; k++) {
        int i = (r->h + WARM_RING_N - r->n + k) % WARM_RING_N;   // 从最老到最新
        if (r->t[i] > now) break;
        best = i; if (now - r->t[i] <= win_ns) break;   // 第一个落进窗口的就是窗口内最早的
    }
    if (best < 0 || now <= r->t[best]) return 0;
    return (double)(done - r->d[best]) * 1e9 / (double)(now - r->t[best]);
}
