# native-test-xstack_argcut：D-PNN6 切栈桩拷栈参数越过栈顶读到不可读页，崩溃处理改 pc 到拷完处照常调用；子进程负对照证场景真缺页。
NATIVE_TEST_OWN += xstack_argcut
ifeq ($(S2A_UNAME),Darwin)
.PHONY: native-test-xstack_argcut
native-test-xstack_argcut:
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -o $(BUILD)/tests/t_xstack_argcut runtime/tests/t_xstack_argcut.c runtime/src/xstack.c runtime/src/entry.S platform/apple/plat_apple.c -Wl,-undefined,dynamic_lookup
	timeout 30 $(BUILD)/tests/t_xstack_argcut
TEST_TARGETS += native-test-xstack_argcut
endif
