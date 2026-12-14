# native-test-nvn_ctl：着色器控制段两种布局（NVN1 / NVN2）的读法 nvn_ctl.h——阶段、代码区长、控制段下限、c1 常量段（#2538 安卓 Switch 2 款按 NVN1 读致黑屏）；纯 C，不需要 GPU / 游戏
NATIVE_TEST_OWN += nvn_ctl
.PHONY: native-test-nvn_ctl
native-test-nvn_ctl:
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) -Igraphics/nvn/gfx/nvn -o $(BUILD)/tests/t_nvn_ctl graphics/nvn/tests/t_nvn_ctl.c
	$(BUILD)/tests/t_nvn_ctl
TEST_TARGETS += native-test-nvn_ctl
