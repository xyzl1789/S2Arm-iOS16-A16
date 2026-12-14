# native-test-cpatch：t_cpatch 链 cpatch.c；cpatch.c 用平台层安全读（plat_mem_read32，FPSLocker 条件锁帧 #2580），所以同 cpatch_levels 另链 platform/apple/plat_apple.c，
#   不走 runtime/build.mk 的通用规则（通用规则只链 runtime/src/<名>.c）
NATIVE_TEST_OWN += cpatch
.PHONY: native-test-cpatch
native-test-cpatch:
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) $(NATIVE_INC) -DS2A_UNIT_TEST -o $(BUILD)/tests/t_cpatch runtime/tests/t_cpatch.c runtime/src/cpatch.c platform/apple/plat_apple.c $(S2A_HOST_WEAK)
	$(BUILD)/tests/t_cpatch
TEST_TARGETS += native-test-cpatch
