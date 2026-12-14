# native-test-nvn_restore_firstuse：本单测的构建规则（runtime/build.mk 末尾按 runtime/tests/mk/*.mk 收进来；新单测只新增一个分片，不改 build.mk）
NATIVE_TEST_OWN += nvn_restore_firstuse
ifeq ($(S2A_UNAME),Darwin)
# #2316：快照恢复后首用的着色器补登记首遇现编（父进程存键表、exec 自己当恢复后的新进程载回）。
$(BUILD)/tests/t_nvn_restore_firstuse: graphics/nvn/tests/t_nvn_restore_firstuse.c graphics/nvn/gfx/nvn/nvn_protos.h $(NVN_TEST_HOST_OBJS) $(NVN_TEST_LIB) $(NVN_TEST_WIDEN)
	$(CC) $(CFLAGS) $(NATIVE_INC) -Igraphics/nvn/gfx/nvn -Igraphics/nvn/gfx/nvn/include \
	  -o $@ graphics/nvn/tests/t_nvn_restore_firstuse.c $(NVN_TEST_HOST_OBJS) $(NVN_TEST_LIB) $(NVN_TEST_WIDEN) \
	  -Wl,-rpath,@executable_path/nvn/widen $(NVN_TEST_WEAK) \
	  -framework Metal -framework Foundation -framework QuartzCore -framework CoreGraphics \
	  -framework ImageIO -framework UniformTypeIdentifiers -lc++
.PHONY: native-test-nvn_restore_firstuse
native-test-nvn_restore_firstuse: $(BUILD)/tests/t_nvn_restore_firstuse
	timeout 60 $(BUILD)/tests/t_nvn_restore_firstuse
TEST_TARGETS += native-test-nvn_restore_firstuse
endif
