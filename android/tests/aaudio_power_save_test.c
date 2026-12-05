// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Host unit test for AAudio power-saving mode (deep_buffer routing, fallback, and buffer size clamp).
#define _POSIX_C_SOURCE 200809L
#include <aaudio/AAudio.h>
#include "../native/aaudio_sink.h"
#include "../native/capacity_affinity.h"
#include "../native/pcm_ring.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>

int s2a_capacity_call_wide(int (*operation)(void *), void *argument, int *result) {
    (void)operation; (void)argument; (void)result; return 0;
}

static AAudioStream g_stream;
static AAudioStreamBuilder g_builder;
static int g_perf_mode = -1, g_sharing_mode = -1, g_usage = -1, g_content_type = -1;
static int g_burst = 192, g_cap = 3840, g_set_buf = -1, g_open_calls = 0;
static int g_reject_power_save = 0;

int eventfd(unsigned int v, int flags) { (void)v; (void)flags; return open("/dev/null", O_RDWR); }
int __android_log_print(int level, const char *tag, const char *fmt, ...) {
    (void)level; (void)tag; (void)fmt; return 0;
}
aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **b) { *b = &g_builder; return AAUDIO_OK; }
void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *b, int v) { (void)b; (void)v; }
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *b, int v) { (void)b; (void)v; }
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *b, int v) { (void)b; (void)v; }
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *b, int v) { (void)b; (void)v; }
void AAudioStreamBuilder_setPerformanceMode(AAudioStreamBuilder *b, int v) { (void)b; g_perf_mode = v; }
void AAudioStreamBuilder_setSharingMode(AAudioStreamBuilder *b, int v) { (void)b; g_sharing_mode = v; }
void AAudioStreamBuilder_setUsage(AAudioStreamBuilder *b, int v) { (void)b; g_usage = v; }
void AAudioStreamBuilder_setContentType(AAudioStreamBuilder *b, int v) { (void)b; g_content_type = v; }
void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *b,
    aaudio_data_callback_result_t (*cb)(AAudioStream *, void *, void *, int32_t), void *u) {
    (void)b; (void)cb; (void)u;
}
void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *b,
    void (*cb)(AAudioStream *, void *, aaudio_result_t), void *u) {
    (void)b; (void)cb; (void)u;
}
int AAudioStreamBuilder_openStream(AAudioStreamBuilder *b, AAudioStream **s) {
    (void)b;
    g_open_calls++;
    if (g_reject_power_save && g_perf_mode == AAUDIO_PERFORMANCE_MODE_POWER_SAVING) {
        *s = NULL;
        return AAUDIO_ERROR_INTERNAL;
    }
    *s = &g_stream;
    return AAUDIO_OK;
}
void AAudioStreamBuilder_delete(AAudioStreamBuilder *b) { (void)b; }
int AAudioStream_getFormat(AAudioStream *s) { (void)s; return AAUDIO_FORMAT_PCM_I16; }
int AAudioStream_getSampleRate(AAudioStream *s) { (void)s; return 48000; }
int AAudioStream_getChannelCount(AAudioStream *s) { (void)s; return 2; }
int AAudioStream_getFramesPerBurst(AAudioStream *s) { (void)s; return g_burst; }
int AAudioStream_getBufferCapacityInFrames(AAudioStream *s) { (void)s; return g_cap; }
int AAudioStream_getBufferSizeInFrames(AAudioStream *s) { (void)s; return g_set_buf > 0 ? g_set_buf : g_burst * 2; }
int AAudioStream_getSharingMode(AAudioStream *s) { (void)s; return g_sharing_mode; }
int AAudioStream_getXRunCount(AAudioStream *s) { (void)s; return 0; }
int AAudioStream_setBufferSizeInFrames(AAudioStream *s, int n) { (void)s; g_set_buf = n; return n; }
int AAudioStream_requestStart(AAudioStream *s) { (void)s; return AAUDIO_OK; }
int AAudioStream_requestPause(AAudioStream *s) { (void)s; return AAUDIO_OK; }
int AAudioStream_requestStop(AAudioStream *s) { (void)s; return AAUDIO_OK; }
int AAudioStream_close(AAudioStream *s) { (void)s; return AAUDIO_OK; }

static int g_bad = 0;
#define CHECK(cond, msg, ...) do {     if (!(cond)) { g_bad++; fprintf(stderr, "FAIL %s:%d: " msg "\n", __FILE__, __LINE__, ##__VA_ARGS__); } } while (0)

static void reset_probe(int burst, int cap, int reject_ps) {
    g_perf_mode = g_sharing_mode = g_usage = g_content_type = g_set_buf = -1;
    g_open_calls = 0;
    g_burst = burst;
    g_cap = cap;
    g_reject_power_save = reject_ps;
}

int main(void) {
    s2a_aaudio *a = NULL;

    // 1. power_save=1, burst=192, cap=3840 -> POWER_SAVING + SHARED + MEDIA/MUSIC + buf=960
    setenv("S2A_AAUDIO_POWER_SAVE", "1", 1);
    reset_probe(192, 3840, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "power_save=1 open failed");
    CHECK(g_perf_mode == AAUDIO_PERFORMANCE_MODE_POWER_SAVING, "power_save=1 perf_mode want=%d got=%d", AAUDIO_PERFORMANCE_MODE_POWER_SAVING, g_perf_mode);
    CHECK(g_sharing_mode == AAUDIO_SHARING_MODE_SHARED, "power_save=1 sharing_mode want=%d got=%d", AAUDIO_SHARING_MODE_SHARED, g_sharing_mode);
    CHECK(g_usage == AAUDIO_USAGE_MEDIA, "power_save=1 usage want=%d got=%d", AAUDIO_USAGE_MEDIA, g_usage);
    CHECK(g_content_type == AAUDIO_CONTENT_TYPE_MUSIC, "power_save=1 content_type want=%d got=%d", AAUDIO_CONTENT_TYPE_MUSIC, g_content_type);
    CHECK(g_set_buf == 960, "power_save=1 burst=192 cap=3840 buf want=960 got=%d", g_set_buf);
    CHECK(g_open_calls == 1, "power_save=1 open_calls want=1 got=%d", g_open_calls);
    s2a_aaudio_close(a); a = NULL;

    // 2. power_save=1, burst=960, cap=3840 -> 2*burst=1920 (>960, <=cap)
    reset_probe(960, 3840, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "power_save=1 burst=960 open failed");
    CHECK(g_set_buf == 1920, "power_save=1 burst=960 cap=3840 buf want=1920 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 3. power_save=1, burst=192, cap=768 -> clamped to cap=768
    reset_probe(192, 768, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "power_save=1 cap clamp open failed");
    CHECK(g_set_buf == 768, "power_save=1 burst=192 cap=768 buf want=768 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 4. power_save=1, burst=128, cap=2048 -> burst-aligned multiple >=960 -> 1024
    reset_probe(128, 2048, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "power_save=1 burst=128 open failed");
    CHECK(g_set_buf == 1024, "power_save=1 burst=128 cap=2048 buf want=1024 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 5. power_save=0, burst=192, cap=3840 -> LOW_LATENCY + EXCLUSIVE + GAME/SONIFICATION + buf=384
    setenv("S2A_AAUDIO_POWER_SAVE", "0", 1);
    reset_probe(192, 3840, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "power_save=0 open failed");
    CHECK(g_perf_mode == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, "power_save=0 perf_mode want=%d got=%d", AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, g_perf_mode);
    CHECK(g_sharing_mode == AAUDIO_SHARING_MODE_EXCLUSIVE, "power_save=0 sharing_mode want=%d got=%d", AAUDIO_SHARING_MODE_EXCLUSIVE, g_sharing_mode);
    CHECK(g_usage == AAUDIO_USAGE_GAME, "power_save=0 usage want=%d got=%d", AAUDIO_USAGE_GAME, g_usage);
    CHECK(g_content_type == AAUDIO_CONTENT_TYPE_SONIFICATION, "power_save=0 content_type want=%d got=%d", AAUDIO_CONTENT_TYPE_SONIFICATION, g_content_type);
    CHECK(g_set_buf == 384, "power_save=0 burst=192 cap=3840 buf want=384 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 6. power_save=0, burst=192, cap=256 -> clamped to cap=256
    reset_probe(192, 256, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "power_save=0 cap clamp open failed");
    CHECK(g_set_buf == 256, "power_save=0 burst=192 cap=256 buf want=256 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 7. power_save=1 rejected by device -> falls back cleanly to LOW_LATENCY + EXCLUSIVE + GAME + buf=384
    setenv("S2A_AAUDIO_POWER_SAVE", "1", 1);
    reset_probe(192, 3840, 1);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "power_save fallback open failed");
    CHECK(g_open_calls == 2, "power_save fallback open_calls want=2 got=%d", g_open_calls);
    CHECK(g_perf_mode == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, "fallback perf_mode want=%d got=%d", AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, g_perf_mode);
    CHECK(g_sharing_mode == AAUDIO_SHARING_MODE_EXCLUSIVE, "fallback sharing_mode want=%d got=%d", AAUDIO_SHARING_MODE_EXCLUSIVE, g_sharing_mode);
    CHECK(g_usage == AAUDIO_USAGE_GAME, "fallback usage want=%d got=%d", AAUDIO_USAGE_GAME, g_usage);
    CHECK(g_content_type == AAUDIO_CONTENT_TYPE_SONIFICATION, "fallback content_type want=%d got=%d", AAUDIO_CONTENT_TYPE_SONIFICATION, g_content_type);
    CHECK(g_set_buf == 384, "fallback burst=192 cap=3840 buf want=384 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    if (g_bad) {
        fprintf(stderr, "aaudio_power_save_test: FAILED (%d failures)\n", g_bad);
        return 1;
    }
    puts("aaudio_power_save_test: PASS (power_save=1/0, buffer clamp, and fallback verified)");
    return 0;
}
