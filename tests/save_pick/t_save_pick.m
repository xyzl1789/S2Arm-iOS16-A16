// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 存档管理选中一项之后怎么走（ios/save_pick.h）。期望按规则手写：文件 = 1 份；文件夹 = 这层加一层子目录里的 .s2asave 数；
//   没有 .s2asave 时只有包住 S2Arm 自己目录的才不拷，其余照旧当其他工具的存档文件夹（#2070）
#import "save_pick.h"
#include <stdio.h>
#include <unistd.h>
static int g_n, g_bad;
#define CHECK(name, want, ...) do { NSString *w = (want), *g = (__VA_ARGS__); g_n++; BOOL ok = [w isEqualToString:g]; if (!ok) g_bad++; printf("%s %s：期望 %s，真结果 %s\n", ok ? "过" : "【不符】", name, w.UTF8String, g.UTF8String); } while (0)
static NSFileManager *fm; static NSString *T;
static NSString *P(NSString *p) { return [T stringByAppendingPathComponent:p]; }
static void put(NSString *p, double age) {
    [fm createDirectoryAtPath:P(p).stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
    [[NSMutableData dataWithLength:1000] writeToFile:P(p) atomically:YES];
    [fm setAttributes:@{ NSFileModificationDate: [NSDate dateWithTimeIntervalSince1970:1e9 - age] } ofItemAtPath:P(p) error:nil];
}
static NSString *plan(NSString *p, NSArray *own) {
    NSArray<NSURL *> *f = nil; enum s2a_save_pick k = s2a_save_pick_plan([NSURL fileURLWithPath:P(p)], own, &f);
    NSArray<NSString *> *n = @[@"一份", @"几份", @"整夹", @"没有"];
    NSMutableArray *names = [NSMutableArray new]; for (NSURL *u in f) [names addObject:u.lastPathComponent];
    return [NSString stringWithFormat:@"%@[%@]", n[k], [names componentsJoinedByString:@","]];
}
int main(void) { @autoreleasepool {
    fm = NSFileManager.defaultManager; T = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"save_pick_%d", getpid()]];
    put(@"Documents/SaveData/save/game.sav", 0); put(@"Documents/games/G/S2A/save-transfer/x", 0);
    NSArray *own = @[P(@"Documents"), P(@"Documents/games/G/S2A/save-transfer")];
    put(@"f/a.s2asave", 0); CHECK("选中的就是文件", @"一份[a.s2asave]", plan(@"f/a.s2asave", own));
    put(@"f/raw.bin", 0); CHECK("选中的是别的文件：照旧交给服务层认", @"一份[raw.bin]", plan(@"f/raw.bin", own));
    CHECK("文件夹里正好一份", @"一份[a.s2asave]", plan(@"f", own));
    put(@"s/sub/b.S2ASAVE", 0); CHECK("一层子目录里正好一份（扩展名大写）", @"一份[b.S2ASAVE]", plan(@"s", own));
    put(@"m/old.s2asave", 90); put(@"m/sub/new.s2asave", 10); CHECK("几份：新的在前", @"几份[new.s2asave,old.s2asave]", plan(@"m", own));
    put(@"deep/x/y/c.s2asave", 0); CHECK("两层子目录里的不找：照旧整夹", @"整夹[]", plan(@"deep", own));
    put(@"jksv/user/main", 0); CHECK("其他工具的存档文件夹（#2070）：整夹", @"整夹[]", plan(@"jksv", own));
    put(@"h/.hid.s2asave", 0); symlink(P(@"f/a.s2asave").fileSystemRepresentation, P(@"h/l.s2asave").fileSystemRepresentation);
    CHECK("隐藏的和链接不算", @"整夹[]", plan(@"h", own));
    CHECK("选到文档目录、里面没有备份：不拷、说没有", @"没有[]", plan(@"Documents", own));
    CHECK("选到文档目录的上级：不拷（上级里有别处的备份就列备份）", @"几份[a.s2asave,old.s2asave]", ({ put(@"f/a.s2asave", 50); plan(@"", own); }));
    CHECK("选到文档目录里的 SaveData（不包住自己的目录）：照旧整夹", @"整夹[]", plan(@"Documents/SaveData", own));
    put(@"Documents/SaveData/d.s2asave", 0); CHECK("选到文档目录、SaveData 里有一份：直接检查它", @"一份[d.s2asave]", plan(@"Documents", own));
    // 多款容器：各款存档位置在 games/<游戏号>/SaveData（第三层），按已知结构找，不靠层数
    [fm removeItemAtPath:P(@"Documents/SaveData/d.s2asave") error:nil];
    put(@"Documents/games/G/SaveData/save/in.s2asave", 30); CHECK("多款容器总文档目录：一款的存档位置里有一份", @"一份[in.s2asave]", plan(@"Documents", own));
    put(@"Documents/games/H/SaveData/h.s2asave", 5); CHECK("多款容器总文档目录：两款各一份，新的在前", @"几份[h.s2asave,in.s2asave]", plan(@"Documents", own));
    CHECK("选到 games 那层（包住事务目录）：同样找得到", @"几份[h.s2asave,in.s2asave]", plan(@"Documents/games", own));
    put(@"Documents/games/G/SaveData/top.s2asave", 1); CHECK("选到一款的目录：只有这一款的，不重复列", @"几份[top.s2asave,in.s2asave]", plan(@"Documents/games/G", own));
    put(@"Documents/games/G/image/res/x.s2asave", 0); CHECK("存档位置以外的深层不找", @"几份[top.s2asave,h.s2asave,in.s2asave]", plan(@"Documents", own));
    put(@"third/games/G/SaveData/z.s2asave", 0); CHECK("普通第三方文件夹仍两层", @"整夹[]", plan(@"third", own));
    CHECK("名字像前缀不算包住", @"整夹[]", ({ put(@"Doc/x", 0); plan(@"Doc", own); }));
    // 负对照：临时副本目标在选中的目录里（改前的写法）拷不成；改后的目标在外面拷得成。在真文件系统上拷
    [fm createDirectoryAtPath:P(@"Documents/games/G/S2A/save-transfer/imports") withIntermediateDirectories:YES attributes:nil error:nil];
    NSError *e = nil; BOOL in = [fm copyItemAtPath:P(@"Documents") toPath:P(@"Documents/games/G/S2A/save-transfer/imports/U") error:&e];
    CHECK("负对照：拷进自己", @"失败 514", [NSString stringWithFormat:@"%@ %ld", in ? @"成功" : @"失败", (long)e.code]);
    [fm removeItemAtPath:P(@"Documents/games/G/S2A/save-transfer/imports") error:nil];
    BOOL out = [fm copyItemAtPath:P(@"Documents") toPath:P(@"outside") error:&e];
    CHECK("临时副本在外面", @"成功", out ? @"成功" : @"失败");
    CHECK("临时副本目录不在文档目录里", @"不在", s2a_save_pick_wraps(NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject, s2a_save_import_dir()) ? @"在" : @"不在");
    [fm removeItemAtPath:T error:nil];
    printf("存档选择：%d 项，不符 %d\n", g_n, g_bad); return g_bad ? 1 : 0;
} }
