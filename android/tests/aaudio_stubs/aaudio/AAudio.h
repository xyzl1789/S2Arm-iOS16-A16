#pragma once
// 宿主使用 NDK 真头的 AAudio 枚举、签名和回调。只补宿主的可用性标注和替身对象。
#ifndef __INTRODUCED_IN
#define __INTRODUCED_IN(api)
#endif
#ifndef __clang__
#define _Nonnull
#define _Nullable
#define _Null_unspecified
#endif
#include_next <aaudio/AAudio.h>
struct AAudioStreamStruct { int unused; };
struct AAudioStreamBuilderStruct { int unused; };
