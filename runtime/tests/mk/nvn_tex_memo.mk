# native-test-nvn_tex_memo：贴图排布记忆与现算逐字段相同（#2303 ⑤，直接 #include nvn_tex.c）；负对照与内存检查编译在 tests/nvn_tex_memo_test.sh；不需要 GPU / 游戏
NATIVE_TEST_OWN += nvn_tex_memo
.PHONY: native-test-nvn_tex_memo
native-test-nvn_tex_memo:
	@mkdir -p $(BUILD)/tests
	$(CC) -std=c11 -O1 -Wall -Wextra -Werror -Igraphics/nvn/gfx/nvn -o $(BUILD)/tests/t_nvn_tex_memo graphics/nvn/tests/t_nvn_tex_memo.c
	$(BUILD)/tests/t_nvn_tex_memo
TEST_TARGETS += native-test-nvn_tex_memo
