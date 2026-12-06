// Measure only the production preparation interval on one captured VS+FS draw.
// The host shader loader is the pool fixture's counting stub in both arms.
#include "../native/gfx_plat/nvk_shader.c"

static int compare_ns(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

int libpack_prepared_bench(const struct rp_shader_req *draw, const struct rp_prog *expected) {
    enum { samples = 1000, warmup = 20 };
    uint64_t ns[2][samples];
    const uint32_t stages = 3;
    struct s2a_direct_compile_context pc = {0};
    if (s2a_direct_provider_compile_context(&pc)) return 0;
    static struct facts facts;
    fill_facts(draw, &pc, &facts, stages, 2);
    struct s2a_input_identity id = {0};
    for (unsigned st = 0; st < 2; ++st) memcpy(id.keys[st], stage_key(st), 8);
    struct work_snap *s = snap_capture(&facts, &id, expected->identity, &pc, stages, 2);
    if (!s) return 0;
    s->epoch = g_progs_epoch;
    const enum libpack_state state = libpack_state_for_gate(s->lp_gate);
    size_t json_bytes = 0;
    int ok = 1;
    for (unsigned i = 0; i < warmup + samples && ok; ++i) {
        for (unsigned pair = 0; pair < 2 && ok; ++pair) {
            unsigned hit = (i ^ pair) & 1;
            uint8_t *json = NULL;
            size_t size = 0;
            uint64_t start = now_ns();
            struct lp_prepare prep = {.snap = s};
            if (hit) {
                prep.options.fixed = 1;
                prep.options.c0_bound = nvn_plat_flag("nvk_c0_bound", 1) != 0;
                prep.options.fu_reflection = atomic_load_explicit(&g_fu_reflection, memory_order_relaxed);
            }
            int fetched = libpack_fetch(s->identity, (const uint8_t (*)[8])s->keys, stages, NULL,
                                        state, &s->f, &s->pc, &json, &size, hit ? &prep : NULL);
            struct entry *e = prep.entry;
            if (fetched && !e && json) e = build_graphics(json, size, s->views, stages, s->identity, 1, NULL);
            free(json);
            if (e) { e->prog.z_raw = 1; e->prog.lib_sourced = 1; }
            int accepted = e && !e->failed && lib_outputs_ok(e, &s->f, 1) && lib_sampled_numeric_ok(e, &s->f);
            uint64_t elapsed = now_ns() - start;
            ok = accepted && (hit ? prep.entry && !size : !prep.entry && size) &&
                 !memcmp(e->prog.identity, expected->identity, sizeof e->prog.identity) &&
                 !memcmp(e->prog.nent, expected->nent, sizeof expected->nent);
            if (!hit) json_bytes = size;
            if (i >= warmup) ns[hit][i - warmup] = elapsed;
            entry_free(e);
        }
    }
    snap_free(s);
    if (!ok) return 0;
    for (unsigned hit = 0; hit < 2; ++hit) {
        qsort(ns[hit], samples, sizeof(uint64_t), compare_ns);
        printf("LibPack prepare arm=%s n=%u warmup=%u json_bytes=%zu p50_ns=%llu p95_ns=%llu\n",
               hit ? "prepared-hit" : "json-build", samples, warmup, json_bytes,
               (unsigned long long)ns[hit][samples / 2 - 1], (unsigned long long)ns[hit][samples * 95 / 100 - 1]);
    }
    return 1;
}
