// SPDX-License-Identifier: Apache-2.0
// 单独编译，不引入完整 NVN。两个等待字共用一个条件变量时，迟到的唤醒也不得丢失。
#include "../host/addr_wait.h"
#ifdef S2A_TEST_CROSS_FILE
void remote_wake_one(void *p);
void remote_wake_all(void *p);
#define addr_wake_one64 remote_wake_one
#define addr_wake_all64 remote_wake_all
#endif
#include <stdio.h>
#include <unistd.h>

enum { rounds = 4000, readers = 3 };
static _Atomic uint64_t head, done, ack[readers];
static void until(_Atomic uint64_t *word, uint64_t target) {
    uint64_t seen;
    while ((seen = atomic_load(word)) < target) addr_wait64(word, seen);
}
static void *copy(void *unused) {
    (void)unused;
    for (uint64_t i = 1; i <= rounds; i++) {
        until(&head, i);
        atomic_store(&done, i);
        addr_wake_all64(&done);
    }
    return NULL;
}
static void *reader(void *arg) {
    _Atomic uint64_t *a = arg;
    for (uint64_t i = 1; i <= rounds; i++) {
        until(&done, i);
        atomic_store(a, i);
        addr_wake_one64(a);
    }
    return NULL;
}
int main(void) {
    alarm(30);
    // 唤醒早于等待，不应阻塞。高 32 位不同，禁止截断。
    _Atomic uint64_t early = UINT64_C(1) << 32;
    addr_wake_one64(&early);
    addr_wait64(&early, 0);
    pthread_t worker, waiters[readers];
    if (pthread_create(&worker, NULL, copy, NULL)) return 1;
    for (int k = 0; k < readers; k++) if (pthread_create(&waiters[k], NULL, reader, &ack[k])) return 2;
    for (uint64_t i = 1; i <= rounds; i++) {
        atomic_store(&head, i);
        addr_wake_one64(&head);
        for (int k = 0; k < readers; k++) until(&ack[k], i);
    }
    if (pthread_join(worker, NULL)) return 3;
    for (int k = 0; k < readers; k++) if (pthread_join(waiters[k], NULL) || ack[k] != rounds) return 4;
    printf("%d 轮，%d 个等待线程，完成字 %llu\n", rounds, readers, (unsigned long long)done);
    return done != rounds;
}
