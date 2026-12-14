# native-test-far_alias：方案 A 代价面集成（#1441）——别名区伸出窗口的映射真走远端缺页代执行（生产 svc_mem.c + layout.c + far.c + 读写模拟器，真信号）
NATIVE_TEST_OWN += far_alias
.PHONY: native-test-far_alias
native-test-far_alias: $(TEST_VAGUARD)
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -o $(BUILD)/tests/t_far_alias runtime/tests/t_far_alias.c runtime/src/svc_mem.c runtime/src/layout.c runtime/src/far.c runtime/src/emul_ld.c runtime/src/emul_st.c $(TEST_VAGUARD)
	$(BUILD)/tests/t_far_alias
TEST_TARGETS += native-test-far_alias
