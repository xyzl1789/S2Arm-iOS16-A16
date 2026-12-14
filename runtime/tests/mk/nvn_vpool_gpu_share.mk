# native-test-nvn_vpool_gpu_share：本单测的构建规则（runtime/build.mk 末尾按 runtime/tests/mk/*.mk 收进来；新单测只新增一个分片，不改 build.mk）
NATIVE_TEST_OWN += nvn_vpool_gpu_share
ifeq ($(S2A_UNAME),Darwin)
# #2382 虚拟池上 GPU 画、换描述采样读到画的内容（物理池对照、先读后画、改映射反例、改映射后再画）；编码线程 0 / 1 各跑一遍
$(BUILD)/tests/t_nvn_vpool_gpu_share: graphics/nvn/tests/t_nvn_vpool_gpu_share.m graphics/nvn/gfx/nvn/nvn_protos.h graphics/nvn/gfx/nvn/include/nvn.h $(NVN_TEST_HOST_OBJS) $(NVN_TEST_LIB) $(NVN_TEST_WIDEN)
	$(CC) $(CFLAGS) -fobjc-arc $(NATIVE_INC) -Igraphics/nvn/gfx/nvn -Igraphics/nvn/gfx/nvn/include \
	  -o $@ graphics/nvn/tests/t_nvn_vpool_gpu_share.m $(NVN_TEST_HOST_OBJS) $(NVN_TEST_LIB) $(NVN_TEST_WIDEN) \
	  -Wl,-rpath,@executable_path/nvn/widen $(NVN_TEST_WEAK) \
	  -framework Metal -framework Foundation -framework QuartzCore -framework CoreGraphics \
	  -framework ImageIO -framework UniformTypeIdentifiers -lc++
.PHONY: native-test-nvn_vpool_gpu_share
native-test-nvn_vpool_gpu_share: $(BUILD)/tests/t_nvn_vpool_gpu_share
	DM_NVN_ENC_THREAD=0 $(BUILD)/tests/t_nvn_vpool_gpu_share
	DM_NVN_ENC_THREAD=1 $(BUILD)/tests/t_nvn_vpool_gpu_share
	@echo '✓ t_nvn_vpool_gpu_share：编码线程 0 / 1 两种模式均通过'
TEST_TARGETS += native-test-nvn_vpool_gpu_share
endif
