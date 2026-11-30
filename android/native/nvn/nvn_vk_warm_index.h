// 大清单的冻结行按登记键领取，对应 Metal warm_od 的「每行只交一次」。这里只存行号，
// 完整键从冻结记录读出：阶段键或程序身份的哈希相撞也不会唤醒无关行。调用方持清单锁。
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../../graphics/nvn/gfx/nvn/nvn_hmap.h"

struct warm_index_key { uint8_t bytes[48]; };
typedef void (*warm_row_key_fn)(const void *, uint32_t, struct warm_index_key *);
// 行号和组号均从 1 开始，0 表示链尾。加载线程把同键的行按冻结顺序串好。
struct warm_row_group { uint32_t first, last, count, collision; };
struct warm_row_index {
    uint32_t *head, *next, mask, ready_n, ready_first, ready_last;
    struct warm_row_group *groups;
    int indexed, collecting;
    struct warm_index_key *early;
    size_t n_early, cap_early;
};

static inline void warm_rows_free(struct warm_row_index *s) {
    free(s->head); free(s->next); free(s->groups); free(s->early);
    memset(s, 0, sizeof *s);
}
static inline void warm_rows_end_collection(struct warm_row_index *s) {
    free(s->early); s->early = NULL; s->cap_early = s->n_early = 0; s->collecting = 0;
}
static inline int warm_rows_claim(struct warm_row_index *s, const struct warm_index_key *key,
                                  const void *plan, warm_row_key_fn row_key) {
    if (!s->indexed) {
        if (!s->collecting) return 0;
        // 同一绑定连续登记只留一份。加载完成时依次重放，跨位置重复仍只交一次。
        if (s->n_early && !memcmp(s->early + s->n_early - 1, key, sizeof *key)) return 0;
        if (s->n_early == s->cap_early) {
            size_t cap = s->cap_early ? s->cap_early * 2 : 32;
            if (cap > SIZE_MAX / sizeof *key) return -1;
            struct warm_index_key *p = realloc(s->early, cap * sizeof *p);
            if (!p) return -1;
            s->early = p; s->cap_early = cap;
        }
        s->early[s->n_early++] = *key;
        return 0;
    }
    if (!s->head) return 0;
    uint32_t bucket = (uint32_t)nvn_hm_hash(key, sizeof *key) & s->mask;
    uint32_t *link = &s->head[bucket];
    while (*link) {
        struct warm_row_group *group = &s->groups[*link - 1];
        struct warm_index_key other;
        row_key(plan, group->first - 1, &other);
        if (memcmp(&other, key, sizeof other)) { link = &group->collision; continue; }
        // 登记只移交整组，行数再多也不用在游戏线程上一行一行复制。
        *link = group->collision;
        if (s->ready_first) s->next[s->ready_last - 1] = group->first;
        else s->ready_first = group->first;
        s->ready_last = group->last;
        s->ready_n += group->count;
        return (int)group->count;
    }
    return 0;
}
static inline uint32_t warm_rows_take(struct warm_row_index *s) {
    uint32_t row = s->ready_first - 1;
    s->ready_first = s->next[row];
    return row;
}
static inline int warm_rows_build(struct warm_row_index *s, uint32_t rows, const void *plan,
                                  warm_row_key_fn row_key) {
    uint32_t buckets = 1;
    while (buckets < rows) buckets *= 2;
    free(s->head); free(s->next); free(s->groups);
    s->head = calloc(buckets, sizeof *s->head);
    s->next = calloc(rows, sizeof *s->next);
    s->groups = malloc((size_t)rows * sizeof *s->groups);
    s->indexed = 1; s->ready_n = s->ready_first = s->ready_last = 0; s->mask = buckets - 1;
    if (!s->head || !s->next || !s->groups) {
        warm_rows_free(s); s->indexed = 1;
        return -1;
    }
    uint32_t group_count = 0;
    for (uint32_t i = 0; i < rows; i++) {
        struct warm_index_key key, other;
        row_key(plan, i, &key);
        uint32_t bucket = (uint32_t)nvn_hm_hash(&key, sizeof key) & s->mask;
        uint32_t g = s->head[bucket];
        while (g) {
            row_key(plan, s->groups[g-1].first - 1, &other);
            if (!memcmp(&key, &other, sizeof key)) break;
            g = s->groups[g-1].collision;
        }
        if (g) {
            struct warm_row_group *group = &s->groups[g-1];
            s->next[group->last - 1] = i + 1;
            group->last = i + 1;
            group->count++;
        } else {
            s->groups[group_count] = (struct warm_row_group){i + 1, i + 1, 1, s->head[bucket]};
            s->head[bucket] = ++group_count;
        }
    }
    for (size_t i = 0; i < s->n_early; i++) warm_rows_claim(s, &s->early[i], plan, row_key);
    warm_rows_end_collection(s);
    return 0;
}
