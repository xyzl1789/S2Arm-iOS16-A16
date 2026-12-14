// 同一链接镜像中的等待者和唤醒者共用状态。调用端循环复查，允许虚假唤醒。
#pragma once
#include <stdint.h>
#include <pthread.h>
#include <stdatomic.h>
#if __has_include(<os/os_sync_wait_on_address.h>) && !defined(S2A_TEST_PTHREAD_WAIT)
#include <os/os_sync_wait_on_address.h>
#define S2A_NATIVE_ADDR_WAIT 1
#else
#define S2A_NATIVE_ADDR_WAIT 0
#endif

// 旧系统共用一把锁。锁内重读与进入等待相对唤醒不可分割，早到的写入也能被看到。
// 两个字共用条件变量，单唤醒也须广播，否则可能只唤醒等待另一个字的线程。
// NVN 测试也会直接包含本头文件。用一个隐藏的弱定义，让 Mach-O 链接器在同一镜像内
// 合并所有源文件的状态，避免各有一份 static 造成跨文件唤醒丢失。
struct s2a_addr_wait_state { pthread_mutex_t mutex; pthread_cond_t changed; };
__attribute__((weak, visibility("hidden"))) struct s2a_addr_wait_state s2a_nvn_addr_state = {
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER
};
#define s2a_addr_mutex s2a_nvn_addr_state.mutex
#define s2a_addr_changed s2a_nvn_addr_state.changed
static inline void addr_wait64(void *w, uint64_t v) {
#if S2A_NATIVE_ADDR_WAIT
    if (__builtin_available(iOS 17.4, macOS 14.4, tvOS 17.4, watchOS 10.4, *)) {
        os_sync_wait_on_address(w, v, sizeof(uint64_t), OS_SYNC_WAIT_ON_ADDRESS_NONE);
        return;
    }
#endif
    pthread_mutex_lock(&s2a_addr_mutex);
    if (atomic_load((_Atomic uint64_t *)w) == v)
        pthread_cond_wait(&s2a_addr_changed, &s2a_addr_mutex);
    pthread_mutex_unlock(&s2a_addr_mutex);
}
static inline void s2a_addr_wake64(void *w, int all) {
#if S2A_NATIVE_ADDR_WAIT
    if (__builtin_available(iOS 17.4, macOS 14.4, tvOS 17.4, watchOS 10.4, *)) {
        if (all) os_sync_wake_by_address_all(w, sizeof(uint64_t), OS_SYNC_WAKE_BY_ADDRESS_NONE);
        else os_sync_wake_by_address_any(w, sizeof(uint64_t), OS_SYNC_WAKE_BY_ADDRESS_NONE);
        return;
    }
#else
    (void)w; (void)all;
#endif
    pthread_mutex_lock(&s2a_addr_mutex);
    pthread_cond_broadcast(&s2a_addr_changed);
    pthread_mutex_unlock(&s2a_addr_mutex);
}
static inline void addr_wake_one64(void *w) { s2a_addr_wake64(w, 0); }
static inline void addr_wake_all64(void *w) { s2a_addr_wake64(w, 1); }
#undef s2a_addr_mutex
#undef s2a_addr_changed
#undef S2A_NATIVE_ADDR_WAIT
