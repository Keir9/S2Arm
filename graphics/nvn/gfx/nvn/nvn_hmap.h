// Open-addressing hash table from fixed-length byte keys -> pointers (linear probing + backward shift on deletion, no tombstones).
// The replay hot path uses it instead of NSDictionary: keys are not boxed, no allocation, a lookup does only one hash + memcmp.
// No locking: callers protect it with their own locks. Ownership of values belongs to the caller (put / del return the replaced / deleted old value). Unit test tests/t_hmap.c.
// 槽位是 AoS：key 与 value 在同一个 stride 里（value 对齐到指针宽度），一次探测只碰一条 cache line；线性探测的相邻槽也在附近。
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *slots; uint32_t klen, cap, n; } nvn_hmap;   // slots[i] 里：key 在 0，value 在 stride - sizeof(void*)

static inline uint32_t nvn_hm_stride(uint32_t klen) {
    const uint32_t a = (uint32_t)sizeof(void *);
    return (klen + a - 1) / a * a + a;
}
static inline uint8_t *nvn_hm_key_at(nvn_hmap *m, uint32_t i) { return m->slots + (size_t)i * nvn_hm_stride(m->klen); }
static inline const uint8_t *nvn_hm_key_at_c(const nvn_hmap *m, uint32_t i) { return m->slots + (size_t)i * nvn_hm_stride(m->klen); }
static inline void *nvn_hm_val_at(const nvn_hmap *m, uint32_t i) {
    void *v; memcpy(&v, m->slots + (size_t)i * nvn_hm_stride(m->klen) + nvn_hm_stride(m->klen) - sizeof v, sizeof v); return v;
}
static inline void nvn_hm_val_set(nvn_hmap *m, uint32_t i, void *v) {
    memcpy(m->slots + (size_t)i * nvn_hm_stride(m->klen) + nvn_hm_stride(m->klen) - sizeof v, &v, sizeof v);
}
static inline uint64_t nvn_hm_hash(const void *k, uint32_t len) {
    const uint8_t *p = k; uint64_t h = 0x9e3779b97f4a7c15ull ^ len;
    for (; len >= 8; p += 8, len -= 8) { uint64_t w; memcpy(&w, p, 8); h = (h ^ w) * 0xff51afd7ed558ccdull; h ^= h >> 32; }
    if (len) { uint64_t w = 0; memcpy(&w, p, len); h = (h ^ w) * 0xff51afd7ed558ccdull; }
    h ^= h >> 33; h *= 0xc4ceb9fe1a85ec53ull; h ^= h >> 33;
    return h;
}
static inline void nvn_hm_init(nvn_hmap *m, uint32_t klen) { memset(m, 0, sizeof *m); m->klen = klen; }
static inline void *nvn_hm_get(const nvn_hmap *m, const void *k) {
    if (!m->n) return NULL;
    const uint32_t stride = nvn_hm_stride(m->klen);
    // 8 字节键（序号、活序号、幽灵、视图缓存、计算管线表，每次绘制查好几次）：按一个字比较，不调 memcmp（照 the reference port「Hash-table lookups of 8-byte keys」，MIT：
    //   M4 Pro 上 3000 项表 6000 万次查找 5.9 → 1.5 ns / 次）。哈希、探测顺序和答案不变
    if (m->klen == 8) {
        uint64_t kw; memcpy(&kw, k, 8);
        for (uint32_t i = (uint32_t)nvn_hm_hash(k, 8) & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) {
            const uint8_t *s = m->slots + (size_t)i * stride;
            void *v; memcpy(&v, s + stride - sizeof v, sizeof v);
            if (!v) return NULL;
            uint64_t w; memcpy(&w, s, 8);
            if (w == kw) return v;
        }
    }
    for (uint32_t i = (uint32_t)nvn_hm_hash(k, m->klen) & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) {
        const uint8_t *s = m->slots + (size_t)i * stride;
        void *v; memcpy(&v, s + stride - sizeof v, sizeof v);
        if (!v) return NULL;
        if (!memcmp(s, k, m->klen)) return v;
    }
}
static inline void *nvn_hm_put(nvn_hmap *m, const void *k, void *v);
static inline void nvn_hm_grow(nvn_hmap *m) {
    nvn_hmap o = *m;
    const uint32_t stride = nvn_hm_stride(m->klen);
    m->cap = o.cap ? o.cap * 2 : 64; m->n = 0;
    m->slots = calloc(m->cap, stride);
    if (!m->slots) abort();
    for (uint32_t i = 0; i < o.cap; i++) {
        void *v = nvn_hm_val_at(&o, i);
        if (v) nvn_hm_put(m, nvn_hm_key_at_c(&o, i), v);
    }
    free(o.slots);
}
// v must not be NULL; returns the old value for the same key (NULL if none)
static inline void *nvn_hm_put(nvn_hmap *m, const void *k, void *v) {
    if ((m->n + 1) * 4 > m->cap * 3) nvn_hm_grow(m);   // Load factor <= 3/4
    const uint32_t stride = nvn_hm_stride(m->klen);
    for (uint32_t i = (uint32_t)nvn_hm_hash(k, m->klen) & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) {
        uint8_t *s = m->slots + (size_t)i * stride;
        void *old; memcpy(&old, s + stride - sizeof old, sizeof old);
        if (!old) { memcpy(s, k, m->klen); memcpy(s + stride - sizeof v, &v, sizeof v); m->n++; return NULL; }
        if (!memcmp(s, k, m->klen)) { memcpy(s + stride - sizeof v, &v, sizeof v); return old; }
    }
}
// After deletion, shift back later entries on the same probe chain to fill the hole, so that a lookup can stop at the first empty slot
static inline void *nvn_hm_del(nvn_hmap *m, const void *k) {
    if (!m->n) return NULL;
    const uint32_t stride = nvn_hm_stride(m->klen);
    uint32_t mask = m->cap - 1, i = (uint32_t)nvn_hm_hash(k, m->klen) & mask;
    for (;; i = (i + 1) & mask) {
        uint8_t *s = m->slots + (size_t)i * stride;
        void *v; memcpy(&v, s + stride - sizeof v, sizeof v);
        if (!v) return NULL;
        if (!memcmp(s, k, m->klen)) break;
    }
    void *old; memcpy(&old, m->slots + (size_t)i * stride + stride - sizeof old, sizeof old);
    for (uint32_t j = i;;) {
        nvn_hm_val_set(m, i, NULL);
        for (;;) {
            j = (j + 1) & mask;
            uint8_t *sj = m->slots + (size_t)j * stride;
            void *vj; memcpy(&vj, sj + stride - sizeof vj, sizeof vj);
            if (!vj) { m->n--; return old; }
            uint32_t h = (uint32_t)nvn_hm_hash(sj, m->klen) & mask;
            if (i <= j ? (i < h && h <= j) : (i < h || h <= j)) continue;   // Ideal position is within (i, j]: cannot move forward
            break;
        }
        memcpy(m->slots + (size_t)i * stride, m->slots + (size_t)j * stride, stride);
        i = j;
    }
}
// Clear; when rel is non-null, call it once for each value (releasing ownership)
static inline void nvn_hm_clear(nvn_hmap *m, void (*rel)(void *)) {
    for (uint32_t i = 0; i < m->cap; i++) {
        void *v = nvn_hm_val_at(m, i);
        if (v) { if (rel) rel(v); nvn_hm_val_set(m, i, NULL); }
    }
    m->n = 0;
}
