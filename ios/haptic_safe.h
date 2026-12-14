// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// CoreHaptics 播放器 / 引擎调用的防抛包装（Mac 前端手柄震动、iOS 手柄震动 / 每位玩家反馈 / 手机马达共用）。
//   引擎被系统停掉（stoppedHandler / resetHandler 刚到、或与之赛跑）时，对播放器调 stopAtTime / startAtTime / sendParameters，
//   CoreHaptics 不走 error 返回，而是 -[CHHapticEngine checkEngineRunning:] 里抛 ObjC 异常，未捕获即整局 abort
//   （诊断 D-APX8 / D-6BCX Mac 0.4.3、D-E8HZ / D-HCS5 iOS 0.3.8：rumbler_reset ← stoppedHandler → PatternPlayer stopAtTime 抛异常）。
//   这里接住：停止类忽略（引擎已停，本来就不响），播放 / 调强度按失败返回，交调用方已有的复位 / 退避重试。
#pragma once
#import <CoreHaptics/CoreHaptics.h>

static inline NSError *s2a_hp_exc_error(NSException *e) {
    return [NSError errorWithDomain:@"S2AHapticException" code:-1 userInfo:@{NSLocalizedDescriptionKey: [NSString stringWithFormat:@"%@: %@", e.name, e.reason ?: @""]}];
}
static inline BOOL s2a_hp_start(id<CHHapticPatternPlayer> p, NSError **err) {
    @try { return [p startAtTime:CHHapticTimeImmediate error:err]; }
    @catch (NSException *e) { if (err) *err = s2a_hp_exc_error(e); return NO; }
}
static inline BOOL s2a_hp_send(id<CHHapticPatternPlayer> p, NSArray<CHHapticDynamicParameter *> *params, NSError **err) {
    @try { return [p sendParameters:params atTime:CHHapticTimeImmediate error:err]; }
    @catch (NSException *e) { if (err) *err = s2a_hp_exc_error(e); return NO; }
}
static inline void s2a_hp_engine_stop(CHHapticEngine *e) {
    if (!e) return;
    @try { [e stopWithCompletionHandler:nil]; } @catch (NSException *x) { (void)x; }
}
// 停播放器。停不下来（返回 NO / 抛异常）就停它的引擎——只记成「已停」的话，这一路马达会一直震到事件末尾（普通播放器一个事件 30 秒），
//   之后游戏发的停止也不再送（调用方以为没在播）。返回 NO：引擎已停，调用方把这一路的播放器、引擎都清空，下次从头建；*err 带出原因
static inline BOOL s2a_hp_stop(id<CHHapticPatternPlayer> p, CHHapticEngine *engine, NSError **err) {
    if (!p) return YES;
    BOOL ok = NO;
    @try { ok = [p stopAtTime:CHHapticTimeImmediate error:err]; } @catch (NSException *e) { if (err) *err = s2a_hp_exc_error(e); }
    if (!ok) s2a_hp_engine_stop(engine);
    return ok;
}
