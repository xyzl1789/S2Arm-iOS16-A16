# 兼容性检查壳不链接原宿主、SwiftUI、游戏、离线着色器或外部框架。
include tools/toolchain.env
IOS16_APP := build/ios16/S2ArmCheck.app
IOS16_FLAGS := -target arm64-apple-ios$(S2A_IOS_COMPAT_MIN) -fobjc-arc -fblocks -Werror=unguarded-availability
IOS16_SOURCES := ios/compat16/Main.m ios/compat16/Probe.m
.PHONY: ios16
ios16:
	mkdir -p $(IOS16_APP)
	xcrun --sdk iphoneos clang $(IOS16_FLAGS) $(IOS16_SOURCES) -framework Foundation -framework UIKit -framework QuartzCore -framework Metal -o $(IOS16_APP)/S2ArmCheck
	/usr/bin/plutil -create xml1 $(IOS16_APP)/Info.plist
	@set -e; for kv in CFBundleIdentifier=com.xyzl.s2arm.compat16 CFBundleExecutable=S2ArmCheck CFBundleName=S2ArmCheck CFBundlePackageType=APPL CFBundleShortVersionString=0.1 CFBundleVersion=1 MinimumOSVersion=$(S2A_IOS_COMPAT_MIN); do \
	  /usr/bin/plutil -insert $${kv%%=*} -string "$${kv#*=}" $(IOS16_APP)/Info.plist; done
	/usr/bin/plutil -insert UILaunchScreen -json '{}' $(IOS16_APP)/Info.plist
	/usr/bin/plutil -insert UIDeviceFamily -json '[1]' $(IOS16_APP)/Info.plist
	/usr/bin/plutil -insert CFBundleSupportedPlatforms -json '["iPhoneOS"]' $(IOS16_APP)/Info.plist
