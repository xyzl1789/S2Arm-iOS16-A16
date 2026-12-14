# native-test-snap_rw_file：本单测的构建规则（runtime/build.mk 末尾按 runtime/tests/mk/*.mk 收进来；新单测只新增一个分片，不改 build.mk）
NATIVE_TEST_OWN += snap_rw_file
ifeq ($(S2A_UNAME),Darwin)
# 即时存档恢复放开内存先定后备（svc_mem.c snap_rw）：预算内匿名、超出的进文件；链生产同一份 vawin / svc_mem / loader / layout / programs / imgpack / launchctx
.PHONY: native-test-snap_rw_file
native-test-snap_rw_file: $(TEST_VAGUARD)
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -o $(BUILD)/tests/t_snap_rw_file runtime/tests/t_snap_rw_file.c runtime/src/vawin.c runtime/src/svc_mem.c runtime/src/loader.c runtime/src/layout.c runtime/src/programs.c runtime/src/imgpack.c runtime/src/launchctx.c -Wl,-undefined,dynamic_lookup -Wl,-weak_library,$(TEST_VAGUARD)
	$(BUILD)/tests/t_snap_rw_file
TEST_TARGETS += native-test-snap_rw_file
endif
