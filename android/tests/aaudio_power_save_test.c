// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Host unit test for AAudio open order: low latency first, power-saving only as fallback, usage stays GAME,
// buffer size clamp, and the open log line.
#define _POSIX_C_SOURCE 200809L
#include <aaudio/AAudio.h>
#include "../native/aaudio_sink.h"
#include "../native/capacity_affinity.h"
#include "../native/pcm_ring.h"
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int s2a_capacity_call_wide(int (*operation)(void *), void *argument, int *result) {
    (void)operation; (void)argument; (void)result; return 0;
}

static AAudioStream g_stream;
static AAudioStreamBuilder g_builder;
static int g_perf_mode = -1, g_sharing_mode = -1, g_usage = -1, g_content_type = -1;
static int g_burst = 192, g_cap = 3840, g_set_buf = -1, g_open_calls = 0;
static int g_reject_low_latency = 0, g_reject_all = 0;
static char g_log[512];

int eventfd(unsigned int v, int flags) { (void)v; (void)flags; return open("/dev/null", O_RDWR); }
int __android_log_print(int level, const char *tag, const char *fmt, ...) {
    (void)level; (void)tag;
    va_list ap; va_start(ap, fmt);
    char line[512];
    int n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (strncmp(line, "AAudio open ", 12) == 0) memcpy(g_log, line, sizeof line);
    return n;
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
    if (g_reject_all || (g_reject_low_latency && g_perf_mode == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY)) {
        *s = NULL;
        return AAUDIO_ERROR_INTERNAL;
    }
    *s = &g_stream;
    return AAUDIO_OK;
}
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *b) { (void)b; return AAUDIO_OK; }
int AAudioStream_getFormat(AAudioStream *s) { (void)s; return AAUDIO_FORMAT_PCM_I16; }
int AAudioStream_getSampleRate(AAudioStream *s) { (void)s; return 48000; }
int AAudioStream_getChannelCount(AAudioStream *s) { (void)s; return 2; }
int AAudioStream_getFramesPerBurst(AAudioStream *s) { (void)s; return g_burst; }
int AAudioStream_getBufferCapacityInFrames(AAudioStream *s) { (void)s; return g_cap; }
int AAudioStream_getBufferSizeInFrames(AAudioStream *s) { (void)s; return g_set_buf > 0 ? g_set_buf : g_burst * 2; }
int AAudioStream_getSharingMode(AAudioStream *s) { (void)s; return g_sharing_mode; }
int AAudioStream_getPerformanceMode(AAudioStream *s) { (void)s; return g_perf_mode; }
int AAudioStream_getXRunCount(AAudioStream *s) { (void)s; return 0; }
int AAudioStream_setBufferSizeInFrames(AAudioStream *s, int n) { (void)s; g_set_buf = n; return n; }
int AAudioStream_requestStart(AAudioStream *s) { (void)s; return AAUDIO_OK; }
int AAudioStream_requestPause(AAudioStream *s) { (void)s; return AAUDIO_OK; }
int AAudioStream_requestStop(AAudioStream *s) { (void)s; return AAUDIO_OK; }
int AAudioStream_close(AAudioStream *s) { (void)s; return AAUDIO_OK; }

static int g_bad = 0;
#define CHECK(cond, msg, ...) do {     if (!(cond)) { g_bad++; fprintf(stderr, "FAIL %s:%d: " msg "\n", __FILE__, __LINE__, ##__VA_ARGS__); } } while (0)

static void reset_probe(int burst, int cap, int reject_ll, int reject_all) {
    g_perf_mode = g_sharing_mode = g_usage = g_content_type = g_set_buf = -1;
    g_open_calls = 0;
    g_burst = burst;
    g_cap = cap;
    g_reject_low_latency = reject_ll;
    g_reject_all = reject_all;
    g_log[0] = 0;
}

int main(void) {
    s2a_aaudio *a = NULL;
    char want[128];

    // 1. 首选低延迟：burst=192, cap=3840 -> LOW_LATENCY + EXCLUSIVE + GAME/SONIFICATION + buf=2*burst=384，只开一次，日志 fallback=0。
    //    旧开关变量设成 1 也不得改回省电首选（开关已删）。
    setenv("S2A_AAUDIO_POWER_SAVE", "1", 1);
    reset_probe(192, 3840, 0, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "low_latency open failed");
    unsetenv("S2A_AAUDIO_POWER_SAVE");
    CHECK(g_perf_mode == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, "low_latency perf_mode want=%d got=%d", AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, g_perf_mode);
    CHECK(g_sharing_mode == AAUDIO_SHARING_MODE_EXCLUSIVE, "low_latency sharing_mode want=%d got=%d", AAUDIO_SHARING_MODE_EXCLUSIVE, g_sharing_mode);
    CHECK(g_usage == AAUDIO_USAGE_GAME, "low_latency usage want=%d got=%d", AAUDIO_USAGE_GAME, g_usage);
    CHECK(g_content_type == AAUDIO_CONTENT_TYPE_SONIFICATION, "low_latency content_type want=%d got=%d", AAUDIO_CONTENT_TYPE_SONIFICATION, g_content_type);
    CHECK(g_set_buf == 384, "low_latency burst=192 cap=3840 buf want=384 got=%d", g_set_buf);
    CHECK(g_open_calls == 1, "low_latency open_calls want=1 got=%d", g_open_calls);
    snprintf(want, sizeof want, "fallback=0 req_perf=%d act_perf=%d req_sharing=%d act_sharing=%d burst=192 buf=384 cap=3840 ",
        AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY, AAUDIO_SHARING_MODE_EXCLUSIVE, AAUDIO_SHARING_MODE_EXCLUSIVE);
    CHECK(strstr(g_log, want) != NULL, "low_latency log want \"%s\" got \"%s\"", want, g_log);
    s2a_aaudio_close(a); a = NULL;

    // 2. 低延迟路径 burst=192, cap=256 -> clamped to cap=256（低延迟不加 960 下限）
    reset_probe(192, 256, 0, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "low_latency cap clamp open failed");
    CHECK(g_set_buf == 256, "low_latency burst=192 cap=256 buf want=256 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 3. 设备拒绝低延迟 -> 回退 POWER_SAVING + SHARED，用途仍 GAME/SONIFICATION，buf=960，开两次，日志 fallback=1
    reset_probe(192, 3840, 1, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "fallback open failed");
    CHECK(g_open_calls == 2, "fallback open_calls want=2 got=%d", g_open_calls);
    CHECK(g_perf_mode == AAUDIO_PERFORMANCE_MODE_POWER_SAVING, "fallback perf_mode want=%d got=%d", AAUDIO_PERFORMANCE_MODE_POWER_SAVING, g_perf_mode);
    CHECK(g_sharing_mode == AAUDIO_SHARING_MODE_SHARED, "fallback sharing_mode want=%d got=%d", AAUDIO_SHARING_MODE_SHARED, g_sharing_mode);
    CHECK(g_usage == AAUDIO_USAGE_GAME, "fallback usage want=%d got=%d", AAUDIO_USAGE_GAME, g_usage);
    CHECK(g_content_type == AAUDIO_CONTENT_TYPE_SONIFICATION, "fallback content_type want=%d got=%d", AAUDIO_CONTENT_TYPE_SONIFICATION, g_content_type);
    CHECK(g_set_buf == 960, "fallback burst=192 cap=3840 buf want=960 got=%d", g_set_buf);
    snprintf(want, sizeof want, "fallback=1 req_perf=%d act_perf=%d req_sharing=%d act_sharing=%d burst=192 buf=960 cap=3840 ",
        AAUDIO_PERFORMANCE_MODE_POWER_SAVING, AAUDIO_PERFORMANCE_MODE_POWER_SAVING, AAUDIO_SHARING_MODE_SHARED, AAUDIO_SHARING_MODE_SHARED);
    CHECK(strstr(g_log, want) != NULL, "fallback log want \"%s\" got \"%s\"", want, g_log);
    s2a_aaudio_close(a); a = NULL;

    // 4. 回退省电 burst=960, cap=3840 -> 2*burst=1920 (>960, <=cap)
    reset_probe(960, 3840, 1, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "fallback burst=960 open failed");
    CHECK(g_set_buf == 1920, "fallback burst=960 cap=3840 buf want=1920 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 5. 回退省电 burst=192, cap=768 -> clamped to cap=768
    reset_probe(192, 768, 1, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "fallback cap clamp open failed");
    CHECK(g_set_buf == 768, "fallback burst=192 cap=768 buf want=768 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 6. 回退省电 burst=128, cap=2048 -> burst-aligned multiple >=960 -> 1024
    reset_probe(128, 2048, 1, 0);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_OK && a != NULL, "fallback burst=128 open failed");
    CHECK(g_set_buf == 1024, "fallback burst=128 cap=2048 buf want=1024 got=%d", g_set_buf);
    s2a_aaudio_close(a); a = NULL;

    // 7. 低延迟与省电都打不开 -> 报原错误，只试两次，不留流
    reset_probe(192, 3840, 0, 1);
    CHECK(s2a_aaudio_open(S2A_PCM_I16, 48000, 2, 100, &a) == AAUDIO_ERROR_INTERNAL && a == NULL, "both rejected want error");
    CHECK(g_open_calls == 2, "both rejected open_calls want=2 got=%d", g_open_calls);
    CHECK(g_log[0] == 0, "both rejected must not log open, got \"%s\"", g_log);

    if (g_bad) {
        fprintf(stderr, "aaudio_power_save_test: FAILED (%d failures)\n", g_bad);
        return 1;
    }
    puts("aaudio_power_save_test: PASS (low latency first, power save fallback, usage GAME, buffer clamp, open log verified)");
    return 0;
}
