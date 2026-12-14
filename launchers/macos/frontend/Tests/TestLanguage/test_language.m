// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 测试进程固定界面语言（只在测试里，不进 App）：测试包一加载（+load，早于任何用例、不管 swift test 过滤选了哪些）
//   就把系统首选语言固定成简体中文。所有测试不再跟着跑测试那台机器的系统语言走：
//   11-20 main 上 ShaderCacheImportTests 断言中文原文「不需要」，补上英文译文后在系统语言是英文的机器上就落空了。
//   用的是 NSUserDefaults 的参数域（同命令行 -AppleLanguages (zh-Hans)）：只在本进程内存里，不写盘、不改这台机器的设置。
//   设置里的语言选择 appLanguage 也在参数域里放成 ""（= 跟随系统，读出来就是上面固定的简中）：11-28 前端包与主包的测试同时跑，
//   两个 xctest 进程共用同一个偏好设置域（cfprefsd 跨进程共享，换 HOME 也隔不开），一边写盘的语言选择会被另一边读到。
//   参数域只在本进程、优先级最高：谁写盘都不影响别的进程读。要测「选过就记住」（真写盘再读回）的用例在用例期间自己撤掉这一项
//   （NXCoreTests.LauncherLanguageTests），用完放回；只是想换个界面语言出图的用例改参数域里的这一项，不写盘
//   要测别的语言的用例照旧显式传语言（Loc(lang:)、language: 参数、detect(preferred:)），不受影响
#import <Foundation/Foundation.h>
#include "test_language.h"

@interface S2ATestLanguage : NSObject
@end
@implementation S2ATestLanguage
+ (void)load {
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    NSMutableDictionary *args = [[d volatileDomainForName:NSArgumentDomain] mutableCopy] ?: [NSMutableDictionary new];
    args[@"AppleLanguages"] = @[@"zh-Hans"];
    args[@"appLanguage"] = @"";
    [d setVolatileDomain:args forName:NSArgumentDomain];
}
@end
