# 独立检查和只读宿主共用相同的 Swift 目录模型。
ifndef S2A_HOST16
include tools/toolchain.env
endif
IOS16_APP := build/ios16/S2ArmCheck.app
IOS16_TARGET := -target arm64-apple-ios$(S2A_IOS_COMPAT_MIN)
IOS16_FLAGS := $(IOS16_TARGET) -fobjc-arc -fblocks -Werror=unguarded-availability
IOS16_BRIDGE := shell/Sources/S2ArmShellBridge
IOS16_MODEL := shell/Sources/ShellUI/ShellInputs.swift shell/Sources/ShellUI/ShellArtwork.swift shell/Sources/S2ArmShellHost/Catalogue.swift
.PHONY: ios16 catalogue-test
ios16:
	mkdir -p $(IOS16_APP)
	xcrun --sdk iphoneos metal -std=metal3.0 -mios-version-min=$(S2A_IOS_COMPAT_MIN) -c ios/compat16/Probe.metal -o build/ios16/Probe.air
	xcrun --sdk iphoneos metallib build/ios16/Probe.air -o $(IOS16_APP)/Probe.metallib
	xcrun --sdk iphoneos clang $(IOS16_FLAGS) -c ios/compat16/Main.m -o build/ios16/main.o
	xcrun --sdk iphoneos clang $(IOS16_FLAGS) -c ios/compat16/Probe.m -o build/ios16/probe.o
	xcrun --sdk iphoneos clang $(IOS16_TARGET) -I$(IOS16_BRIDGE)/include -c $(IOS16_BRIDGE)/s2a_shell.c -o build/ios16/bridge.o
	xcrun --sdk iphoneos swiftc $(IOS16_TARGET) -sdk "$$(xcrun --sdk iphoneos --show-sdk-path)" -parse-as-library -O -wmo -D S2A_CATALOGUE_ONLY \
	  -import-objc-header $(IOS16_BRIDGE)/include/s2a_shell.h $(IOS16_MODEL) ios/compat16/Library.swift \
	  build/ios16/main.o build/ios16/probe.o build/ios16/bridge.o -framework UIKit -framework QuartzCore -framework Metal -o $(IOS16_APP)/S2ArmCheck
	printf '%s\n' '{"schema":1,"games":[]}' > $(IOS16_APP)/s2a_catalogue.json
	/usr/bin/plutil -create xml1 $(IOS16_APP)/Info.plist
	@set -e; for kv in CFBundleIdentifier=com.xyzl.s2arm.compat16 CFBundleExecutable=S2ArmCheck CFBundleName=S2ArmCheck CFBundlePackageType=APPL CFBundleShortVersionString=0.1 CFBundleVersion=1 MinimumOSVersion=$(S2A_IOS_COMPAT_MIN); do \
	  /usr/bin/plutil -insert $${kv%%=*} -string "$${kv#*=}" $(IOS16_APP)/Info.plist; done
	/usr/bin/plutil -insert UILaunchScreen -json '{}' $(IOS16_APP)/Info.plist
	/usr/bin/plutil -insert UIApplicationSceneManifest -json '{"UIApplicationSupportsMultipleScenes":false,"UISceneConfigurations":{"UIWindowSceneSessionRoleApplication":[{"UISceneConfigurationName":"Default","UISceneDelegateClassName":"CompatScene"}]}}' $(IOS16_APP)/Info.plist
	/usr/bin/plutil -insert UIDeviceFamily -json '[1]' $(IOS16_APP)/Info.plist
	/usr/bin/plutil -insert CFBundleSupportedPlatforms -json '["iPhoneOS"]' $(IOS16_APP)/Info.plist

# 在同版只读宿主构建后单独链接，避免把会话测试或实验开关带入应用。
.PHONY: gal-session-test
gal-session-test:
	mkdir -p build/ios16
	xcrun --sdk iphoneos clang $(IOS16_TARGET) -O2 -Wall -Wextra -Werror \
	  ios/compat16/tests/t_gal_session.c ios/compat16/LibcppAbort.c \
	  build/gal/ios16/libnxgal.a build/dsx/ios16/ios/libdsx.a -lc++ -lz \
	  -framework Metal -framework Foundation -framework QuartzCore -framework CoreGraphics -framework UIKit \
	  -o build/ios16/gal-session

catalogue-test:
	mkdir -p build/ios16
	xcrun --sdk macosx swiftc -parse-as-library -D S2A_CATALOGUE_ONLY $(IOS16_MODEL) tests/ios16_catalogue.swift -framework CoreGraphics -framework ImageIO -o build/ios16/catalogue-test
	build/ios16/catalogue-test
