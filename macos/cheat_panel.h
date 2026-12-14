// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#import <AppKit/AppKit.h>

NSString *s2a_mac_cheat_text(NSString *key, NSString *fallback);

@interface S2ACheatPanel : NSVisualEffectView
- (instancetype)initWithDirectory:(NSURL *)directory titleID:(uint64_t)titleID buildID:(NSString *)buildID close:(void (^)(void))close;
- (void)handleKeyDown:(NSEvent *)event;
- (void)navigateHeld:(NSInteger)direction atTime:(NSTimeInterval)now;
- (void)toggleSelection;
@end
