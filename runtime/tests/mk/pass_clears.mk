# native-test-pass_clears：开遍清除判定与原先两步逐项相同（#2303 ④，nvn_pass_clears.h）；负对照在 tests/nvn_pass_clears_test.sh；不需要 GPU / 游戏
NATIVE_TEST_OWN += pass_clears
.PHONY: native-test-pass_clears
native-test-pass_clears:
	@mkdir -p $(BUILD)/tests
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Werror -o $(BUILD)/tests/t_pass_clears graphics/nvn/tests/t_pass_clears.c
	$(BUILD)/tests/t_pass_clears
TEST_TARGETS += native-test-pass_clears
