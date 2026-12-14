# native-test-snap_memfile：本单测的构建规则（runtime/build.mk 末尾按 runtime/tests/mk/*.mk 收进来；新单测只新增一个分片，不改 build.mk）
NATIVE_TEST_OWN += snap_memfile
ifeq ($(S2A_UNAME),Darwin)
# 即时存档页内容文件逐条读：占满地址空间，整份映射必败、逐条读成功（负对照在同一次进程里）
.PHONY: native-test-snap_memfile
native-test-snap_memfile:
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) -Wno-unused-function -o $(BUILD)/tests/t_snap_memfile runtime/tests/t_snap_memfile.c
	$(BUILD)/tests/t_snap_memfile
TEST_TARGETS += native-test-snap_memfile
endif
