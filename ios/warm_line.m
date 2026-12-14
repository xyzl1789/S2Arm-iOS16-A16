// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#import "warm_line.h"
#import "s2a_l10n.h"
#include <math.h>

NSString *s2a_warm_count(long n, BOOL roundUp) {
    if (n < 0) n = 0;
    if (n < 1000) return [NSString stringWithFormat:@"%ld", n];
    if (n < 10000) {
        long tenths = roundUp ? (n + 99) / 100 : n / 100;   // 百位以下截掉 / 进上去
        return tenths % 10 ? [NSString stringWithFormat:@"%ld.%ldk", tenths / 10, tenths % 10] : [NSString stringWithFormat:@"%ldk", tenths / 10];
    }
    return [NSString stringWithFormat:@"%ldk", roundUp ? (n + 999) / 1000 : n / 1000];
}

NSString *s2a_warm_menu_line(int phase, long total, long done, double rate, long firstPending) {
    BOOL listLeft = (phase == 1 || phase == 2) && total > 0 && done < total;   // 加载页 / 后台继续、清单还有没编完的
    if (!listLeft && firstPending <= 0) return nil;
    NSMutableString *s;
    if (listLeft) {
        s = [NSMutableString stringWithFormat:S2AL(@"vpad.warm.progress"), s2a_warm_count(done, NO), s2a_warm_count(total, YES)];
        if (rate > 0 && isfinite(rate)) {   // 速率还没测出来（刚开始 / 停住）就不写剩余时间
            long secs = (long)ceil((double)(total - done) / rate);
            if (secs < 120) [s appendFormat:S2AL(@"vpad.warm.etaSeconds"), secs < 1 ? 1 : secs];
            else [s appendFormat:S2AL(@"vpad.warm.etaMinutes"), (secs + 59) / 60];
        }
    } else {
        s = [S2AL(@"vpad.warm.title") mutableCopy];
    }
    if (firstPending > 0) [s appendFormat:S2AL(@"vpad.warm.first"), firstPending];
    return s;
}
