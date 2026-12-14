// Switch 2 直连档：宿主触发的 SystemEvent 与 nn::vi::GetDisplayVsyncEvent 的宿主实现（苹果与安卓共用）。
//   12-05 从 nvn2_codec.c（Apple 视频解码，安卓不链）搬出：原先只在那里的构造函数登记，安卓单库里 nvn2_vi_entry 拿不到实现，
//   Switch 2 款导入 GetDisplayVsyncEvent 照原路径进 sdk（要 nn::gs 已启动），起局后崩（诊断 D-3XCK 四局都有这条红）。
//   这里只依赖原生层事件（s2a_event_*）与客体符号表（guest_sym），没有平台框架。
#include "nvn2.h"
#include "../../host/hle.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

static void *gsym(const char *n) { void *p = guest_sym(n); if (!p) die("Switch 2 宿主事件：游戏 SDK 缺符号 %s", n); return p; }

// ---------- 宿主触发的 SystemEvent：原生层事件 + SDK 自己的 AttachReadableHandleToSystemEvent 填游戏的 SystemEventType ----------
// 游戏线程上调（Attach 是 SDK 代码）。返回原生事件号：任何线程 s2a_event_signal / s2a_event_clear；游戏照常用 SDK 的 Wait / TryWait / 多重等待（读端句柄走 svc）
uint64_t nvn2_sev_attach(void *sev, int autoclear) {
    uint32_t hr = 0; uint64_t ev = s2a_event_create(&hr, NULL);
    if (!ev) die("Switch 2 宿主事件：建事件失败（句柄表满）");
    static void (*attach)(void *, uint32_t, int, int);
    if (!attach) attach = (void (*)(void *, uint32_t, int, int))gsym("_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE");
    // 托管：SDK 销毁事件时关掉这个句柄；清除方式 0 = 手动、1 = 自动
    attach(sev, hr, 1, autoclear ? 1 : 0);
    return ev;
}

// ---------- nn::vi::GetDisplayVsyncEvent（nvn2.c 的 vi 接管表弱引用）----------
// 金刚 / raiders（11-04，main 导入）：Switch 2 sdk 原路径要 nn::gs 已启动，中止。宿主事件挂到游戏 SystemEvent（托管、自动清除），宿主线程按 60 Hz 触发。
//   事实取自 参考实现（MIT）dm/host/hle_sdk16.c h_vi_VsyncEvent（777a5f6c），代码自写
static uint64_t mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
// 线程随会话走（审计 P1-80）：起线程时记下会话代号，进程内重启（会话代号变了）就退出并放掉自己那份事件引用。原先永不退出，每局多留一条 60 Hz 醒的线程、一直给上一局的事件发信号
// 弱链接[nvntest]：s2a_session_generation（会话代号，runtime/src/session.c；NVN 单测不链原生层，链接行按这行放行未定义，runtime/build.mk 自动收）
unsigned s2a_session_generation(void) __attribute__((weak));
typedef struct { uint64_t ev; unsigned gen; } vi_vs_arg;
static _Atomic int g_vi_vs_live;   // 活着的 vsync 线程数（单测读）
int nvn2_vi_vsync_live(void) { return atomic_load(&g_vi_vs_live); }
static void *vi_vsync_thread(void *p) {
    vi_vs_arg a = *(vi_vs_arg *)p; free(p);
    const uint64_t period = 1000000000ull / 60;
    for (uint64_t next = mono_ns() + period;; next += period) {
        uint64_t t = mono_ns(); if (next > t) { struct timespec ts = {(time_t)((next - t) / 1000000000ull), (long)((next - t) % 1000000000ull)}; nanosleep(&ts, NULL); }
        if (s2a_session_generation && s2a_session_generation() != a.gen) break;   // 这一局结束了
        s2a_event_signal(a.ev);
        if (mono_ns() > next + 4 * period) next = mono_ns();   // 落后太多不追（机器卡住后不连发）
    }
    s2a_event_release(a.ev); atomic_fetch_sub(&g_vi_vs_live, 1);
    return NULL;
}
uint32_t nvn2_vi_vsync_event(void *sev, void *disp) {
    (void)disp; uint64_t ev = nvn2_sev_attach(sev, 1); pthread_t th;
    vi_vs_arg *a = malloc(sizeof *a); if (!a) die("vi::GetDisplayVsyncEvent：内存不足");
    a->ev = ev; a->gen = s2a_session_generation ? s2a_session_generation() : 0; atomic_fetch_add(&g_vi_vs_live, 1);
    if (pthread_create(&th, NULL, vi_vsync_thread, a)) die("vi::GetDisplayVsyncEvent：起不了宿主 vsync 线程");
    pthread_detach(th);
    LOG("vi::GetDisplayVsyncEvent：宿主线程按 60 Hz 触发（自动清除）"); return 0;
}

// 构造函数登记两项接管（nvn2.c 的接管表对本文件只有弱依赖：图形单测不链本文件时这一族不接管）
__attribute__((constructor)) static void vi_vsync_reg(void) { nvn2_vi_vsync_register((void *)nvn2_vi_vsync_event); nvn2_sev_attach_register(nvn2_sev_attach); }
