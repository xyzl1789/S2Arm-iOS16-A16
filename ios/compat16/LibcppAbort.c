// SPDX-License-Identifier: Apache-2.0
// iOS 16.3.1 的 libc++ 缺少这个入口。旧宿主即使没有触发断言，
// dyld 也会在 main 前因强引用退出。仅在兼容宿主内部满足 Darwin C++ ABI。
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

__attribute__((visibility("hidden"), noreturn, format(printf, 1, 2)))
void s2a_verbose_abort(const char *format, ...)
    __asm__("__ZNSt3__122__libcpp_verbose_abortEPKcz");

void s2a_verbose_abort(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    abort();
}
