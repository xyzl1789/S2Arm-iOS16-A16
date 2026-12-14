// SPDX-License-Identifier: Apache-2.0
#import <UIKit/UIKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import "../../shell/Sources/S2ArmShellBridge/include/s2a_shell.h"

extern NSString *s2a_compat_probe(CAMetalLayer *layer);

@interface CompatScreen : UIViewController
@property(nonatomic, strong) CAMetalLayer *preview;
@end
@implementation CompatScreen
- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"Metal 检查";
    self.view.backgroundColor = UIColor.systemGroupedBackgroundColor;
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"检查 Metal" style:UIBarButtonItemStylePlain target:self action:@selector(checkMetal)];
    self.preview = [CAMetalLayer layer];
    self.preview.device = MTLCreateSystemDefaultDevice();
    self.preview.pixelFormat = MTLPixelFormatBGRA8Unorm;
    self.preview.drawableSize = CGSizeMake(96, 28);
    [self.view.layer addSublayer:self.preview];
    UILabel *hint = [UILabel new];
    hint.numberOfLines = 0;
    hint.text = @"点右上角检查 Metal。绿色表示 GPU 读回了预期的数值 42。";
    hint.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    hint.adjustsFontForContentSizeCategory = YES;
    hint.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:hint];
    [NSLayoutConstraint activateConstraints:@[
        [hint.leadingAnchor constraintEqualToAnchor:self.view.layoutMarginsGuide.leadingAnchor],
        [hint.trailingAnchor constraintEqualToAnchor:self.view.layoutMarginsGuide.trailingAnchor],
        [hint.topAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor constant:80]
    ]];
}
- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    self.preview.frame = CGRectMake(self.view.layoutMargins.left, self.view.safeAreaInsets.top + 24, 96, 28);
}
- (void)checkMetal {
    self.navigationItem.rightBarButtonItem.enabled = NO;
    CAMetalLayer *layer = self.preview;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *result = s2a_compat_probe(layer);
        dispatch_async(dispatch_get_main_queue(), ^{
            self.navigationItem.rightBarButtonItem.enabled = YES;
            if (!self.view.window) return;
            UIAlertController *alert = [UIAlertController alertControllerWithTitle:@"Metal 检查" message:result preferredStyle:UIAlertControllerStyleAlert];
            [alert addAction:[UIAlertAction actionWithTitle:@"知道了" style:UIAlertActionStyleDefault handler:nil]];
            [self presentViewController:alert animated:YES completion:nil];
        });
    });
}
@end

@interface CompatScene : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow *window;
@end
@implementation CompatScene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    if (![scene isKindOfClass:UIWindowScene.class]) return;
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    NSString *path = [NSBundle.mainBundle pathForResource:@"s2a_catalogue" ofType:@"json"];
    UIViewController *library = (__bridge_transfer UIViewController *)s2a_shell_library_vc(path.fileSystemRepresentation);
    library.tabBarItem = [[UITabBarItem alloc] initWithTitle:@"游戏库" image:[UIImage systemImageNamed:@"rectangle.stack"] tag:0];
    UIViewController *metal = [[UINavigationController alloc] initWithRootViewController:[CompatScreen new]];
    metal.tabBarItem = [[UITabBarItem alloc] initWithTitle:@"Metal 检查" image:[UIImage systemImageNamed:@"cpu"] tag:1];
    UITabBarController *tabs = [UITabBarController new];
    tabs.viewControllers = @[library, metal];
    self.window.rootViewController = tabs;
    [self.window makeKeyAndVisible];
}
@end

@interface CompatDelegate : UIResponder <UIApplicationDelegate>
@end
@implementation CompatDelegate
@end
#ifdef S2A_READONLY_HOST16
int s2a_compat_main(int argc, char **argv) {
#else
int main(int argc, char **argv) {
#endif
    @autoreleasepool { return UIApplicationMain(argc, argv, nil, NSStringFromClass(CompatDelegate.class)); }
}
