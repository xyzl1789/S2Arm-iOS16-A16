// SPDX-License-Identifier: Apache-2.0
#import <UIKit/UIKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

extern NSString *s2a_compat_probe(CAMetalLayer *layer);

@interface CompatScreen : UITableViewController
@property(nonatomic, copy) NSArray<NSString *> *titles;
@property(nonatomic, strong) CAMetalLayer *preview;
@end
@implementation CompatScreen
- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"S2Arm 兼容性检查";
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"检查 Metal" style:UIBarButtonItemStylePlain target:self action:@selector(checkMetal)];
    self.tableView.allowsSelection = NO;
    self.tableView.tableHeaderView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 44)];
    self.preview = [CAMetalLayer layer];
    self.preview.device = MTLCreateSystemDefaultDevice();
    self.preview.pixelFormat = MTLPixelFormatBGRA8Unorm;
    self.preview.frame = CGRectMake(20, 8, 96, 28);
    self.preview.drawableSize = CGSizeMake(96, 28);
    [self.tableView.tableHeaderView.layer addSublayer:self.preview];
    NSURL *url = [NSBundle.mainBundle URLForResource:@"s2a_catalogue" withExtension:@"json"];
    NSData *data = url ? [NSData dataWithContentsOfURL:url] : nil;
    id doc = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    NSMutableArray *titles = [NSMutableArray array];
    if ([doc isKindOfClass:NSDictionary.class] && [doc[@"schema"] isEqual:@1] && [doc[@"games"] isKindOfClass:NSArray.class]) {
        for (id entry in doc[@"games"]) {
            if (![entry isKindOfClass:NSDictionary.class]) continue;
            NSString *name = entry[@"name"];
            if ([name isKindOfClass:NSString.class] && name.length) [titles addObject:name];
        }
    }
    self.titles = titles;
}
- (NSString *)tableView:(UITableView *)tableView titleForHeaderInSection:(NSInteger)section {
    return self.titles.count ? @"包内目录 · 只读" : @"未找到可显示的包内目录";
}
- (NSString *)tableView:(UITableView *)tableView titleForFooterInSection:(NSInteger)section {
    return @"当前版本仅供检查。完整渲染器依赖 iOS 18 的 Metal 驻留集，暂不能启动游戏。";
}
- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section { return self.titles.count; }
- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)path {
    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:@"title"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"title"];
    UIListContentConfiguration *config = cell.defaultContentConfiguration;
    config.text = self.titles[path.row];
    cell.contentConfiguration = config;
    return cell;
}
- (void)checkMetal {
    self.navigationItem.rightBarButtonItem.enabled = NO;
    CAMetalLayer *layer = self.preview;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *result = s2a_compat_probe(layer);
        dispatch_async(dispatch_get_main_queue(), ^{
            self.navigationItem.rightBarButtonItem.enabled = YES;
            UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"Metal 检查" message:result preferredStyle:UIAlertControllerStyleAlert];
            [alert addAction:[UIAlertAction actionWithTitle:@"知道了" style:UIAlertActionStyleDefault handler:nil]];
            [self presentViewController:alert animated:YES completion:nil];
        });
    });
}
@end

@interface CompatDelegate : UIResponder <UIApplicationDelegate>
@property(nonatomic, strong) UIWindow *window;
@end
@implementation CompatDelegate
- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)options {
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [[UINavigationController alloc] initWithRootViewController:[[CompatScreen alloc] initWithStyle:UITableViewStyleInsetGrouped]];
    [self.window makeKeyAndVisible];
    return YES;
}
@end
int main(int argc, char **argv) {
    @autoreleasepool { return UIApplicationMain(argc, argv, nil, NSStringFromClass(CompatDelegate.class)); }
}
