# native-test-warm_line：齿轮菜单的后台预热行（ios/warm_line.m，#502），纯 Foundation 宿主直跑；文案取 ios/l10n/zh-Hans.lproj 的真表
NATIVE_TEST_OWN += warm_line
.PHONY: native-test-warm_line
native-test-warm_line:
	@mkdir -p $(BUILD)/tests/warm_line
	$(CC) $(CFLAGS) $(NATIVE_INC) -fobjc-arc -framework Foundation -o $(BUILD)/tests/warm_line/t_warm_line runtime/tests/t_warm_line.m ios/warm_line.m
	@rm -rf $(BUILD)/tests/warm_line/zh-Hans.lproj && cp -R ios/l10n/zh-Hans.lproj $(BUILD)/tests/warm_line/
	$(BUILD)/tests/warm_line/t_warm_line
TEST_TARGETS += native-test-warm_line
