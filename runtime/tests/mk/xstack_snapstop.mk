# native-test-xstack_snapstop：即时存档恢复的线程停在它那层门帧时，停线程的判据认得出（xstack.c sw_xstack_snap_enter / sw_xstack_stop_boundary）
NATIVE_TEST_OWN += xstack_snapstop
ifeq ($(S2A_UNAME),Darwin)
.PHONY: native-test-xstack_snapstop
native-test-xstack_snapstop:
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -o $(BUILD)/tests/t_xstack_snapstop runtime/tests/t_xstack_snapstop.c runtime/src/xstack.c runtime/src/entry.S platform/apple/plat_apple.c -Wl,-undefined,dynamic_lookup
	timeout 30 $(BUILD)/tests/t_xstack_snapstop
TEST_TARGETS += native-test-xstack_snapstop
endif
