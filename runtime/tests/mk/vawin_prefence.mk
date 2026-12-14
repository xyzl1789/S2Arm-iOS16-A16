# native-test-vawin_prefence：本单测的构建规则（runtime/build.mk 末尾按 runtime/tests/mk/*.mk 收进来；新单测只新增一个分片，不改 build.mk）
NATIVE_TEST_OWN += vawin_prefence
ifeq ($(S2A_UNAME),Darwin)
# 乙布局起宿主前围别名区伸出段的判定（vawin.c s2a_window_prefence_range）
.PHONY: native-test-vawin_prefence
native-test-vawin_prefence: $(TEST_VAGUARD)
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -o $(BUILD)/tests/t_vawin_prefence runtime/tests/t_vawin_prefence.c runtime/src/vawin.c -Wl,-weak_library,$(TEST_VAGUARD)
	$(BUILD)/tests/t_vawin_prefence
TEST_TARGETS += native-test-vawin_prefence
endif
