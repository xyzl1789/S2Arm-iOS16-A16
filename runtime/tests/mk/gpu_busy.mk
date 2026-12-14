# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# native-test-gpu_busy：GPU 忙累计（hle_nvn.c s2a_gpu_busy_ms 的账；纯状态，不连宿主 / Metal）：没有读数前 -1，有了真实读数才开始累加
NATIVE_TEST_OWN += gpu_busy
$(BUILD)/tests/t_gpu_busy: graphics/nvn/tests/t_gpu_busy.c graphics/nvn/gfx/nvn/nvn_gpu_busy.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Igraphics/nvn/gfx/nvn -o $@ graphics/nvn/tests/t_gpu_busy.c
.PHONY: native-test-gpu_busy
native-test-gpu_busy: $(BUILD)/tests/t_gpu_busy
	$(BUILD)/tests/t_gpu_busy
TEST_TARGETS += native-test-gpu_busy
