# native-test-vawin_topfile：本单测的构建规则（runtime/build.mk 末尾按 runtime/tests/mk/*.mk 收进来；新单测只新增一个分片，不改 build.mk）
NATIVE_TEST_OWN += vawin_topfile
ifeq ($(S2A_UNAME),Darwin)
.PHONY: native-test-vawin_topfile
native-test-vawin_topfile: $(TEST_VAGUARD)
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -Dvm_region_recurse_64=s2a_test_region -c runtime/src/vawin.c -o $(BUILD)/tests/vawin_topfile.o
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -o $(BUILD)/tests/t_vawin_topfile runtime/tests/t_vawin_topfile.c $(BUILD)/tests/vawin_topfile.o -Wl,-weak_library,$(TEST_VAGUARD)
	$(BUILD)/tests/t_vawin_topfile
TEST_TARGETS += native-test-vawin_topfile
endif
