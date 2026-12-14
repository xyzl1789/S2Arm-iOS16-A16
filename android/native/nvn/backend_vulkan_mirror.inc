// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
void nvn_gpu_buf_mirror_track(nvn_gpu_buf b, nvn_gpu_mirror_snapshot_fn snapshot, const void *user) {
    b->mirror_tracked = 1;
    b->mirror_snapshot = snapshot;
    b->mirror_snapshot_user = user;
}

// 同一个原子字把关门与在途计数排序。最高位只在下一次 open 复位。
#define MIRROR_UPLOAD_CLOSED (UINT32_C(1) << 31)
_Static_assert(sizeof(unsigned) == sizeof(uint32_t) && ATOMIC_INT_LOCK_FREE == 2,
               "mirror uploads need lock-free 32-bit atomics");
static _Atomic unsigned g_mirror_uploads = MIRROR_UPLOAD_CLOSED;
// 仅终态遇到已准入的 memcpy 时等待。进程寿命容纳退到 0 后迟到的唤醒。
static pthread_mutex_t g_mirror_drain_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_mirror_drain_cv = PTHREAD_COND_INITIALIZER;

static int mirror_upload_enter(void) {
    unsigned state = atomic_load_explicit(&g_mirror_uploads, memory_order_relaxed);
    while (state < MIRROR_UPLOAD_CLOSED - 1) {
        if (atomic_compare_exchange_weak_explicit(&g_mirror_uploads, &state, state + 1,
                                                  memory_order_acq_rel, memory_order_relaxed))
            return 1;
    }
    return 0;
}

static void mirror_upload_leave(void) {
    if (atomic_fetch_sub_explicit(&g_mirror_uploads, 1, memory_order_acq_rel) == (MIRROR_UPLOAD_CLOSED | 1)) {
        pthread_mutex_lock(&g_mirror_drain_mu);
        pthread_cond_signal(&g_mirror_drain_cv);
        pthread_mutex_unlock(&g_mirror_drain_mu);
    }
}

// 持 g_mu，先封新准入，等已准入复制结束，再发布终态。
// 计数区间内不会取 g_mu；结束复制后才退计数。
static void mirror_upload_close_locked(void) {
    const unsigned before = atomic_fetch_or_explicit(&g_mirror_uploads, MIRROR_UPLOAD_CLOSED, memory_order_acq_rel);
    if (!(before & (MIRROR_UPLOAD_CLOSED - 1))) return;
#ifdef S2A_MIRROR_UPLOAD_TEST
    extern void nvn_gpu_vk_test_mirror_upload_sealed(void);
    nvn_gpu_vk_test_mirror_upload_sealed();
#endif
    pthread_mutex_lock(&g_mirror_drain_mu);
    while (atomic_load_explicit(&g_mirror_uploads, memory_order_acquire) != MIRROR_UPLOAD_CLOSED)
        pthread_cond_wait(&g_mirror_drain_cv, &g_mirror_drain_mu);
    pthread_mutex_unlock(&g_mirror_drain_mu);
}

int nvn_gpu_buf_mirror_upload(nvn_gpu_buf b, uint64_t off, const void *src, uint64_t bytes) {
    if (!b || !src || !bytes || !mirror_upload_enter()) return 0;
    const int writable = b->mirror_tracked && b->mapped &&
                         (b->memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) &&
                         off <= b->bytes && bytes <= b->bytes - off;
    if (writable) memcpy(b->mapped + off, src, (size_t)bytes);
    mirror_upload_leave();
    return writable;
}
