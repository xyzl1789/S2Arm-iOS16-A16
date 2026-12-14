# native-test-pool_find_fast：宿主并发查池与换池，直接链接生产 rp_entry.c。
NATIVE_TEST_OWN += pool_find_fast
ifeq ($(shell uname -s),Darwin)
POOL_FIND_FAST_LDFLAGS = -Wl,-dead_strip -Wl,-exported_symbol,_main
else
POOL_FIND_FAST_LDFLAGS = -Wl,--gc-sections
endif

.PHONY: native-test-pool_find_fast native-test-pool_find_fast-tsan
native-test-pool_find_fast-tsan: POOL_FIND_FAST_SAN = -fsanitize=thread
native-test-pool_find_fast native-test-pool_find_fast-tsan:
	@mkdir -p $(BUILD)/tests
	$(CC) -std=c11 -D_DEFAULT_SOURCE -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -pthread $(POOL_FIND_FAST_SAN) \
	  -I. -Igraphics/nvn/replay -Igraphics/nvn/gfx/nvn -Igraphics/nvn/gfx/nvn/include -Igraphics/nvn/gfx/tex \
	  -o $(BUILD)/tests/$@ graphics/nvn/tests/t_pool_find_fast.c graphics/nvn/replay/rp_entry.c $(POOL_FIND_FAST_LDFLAGS)
	$(BUILD)/tests/$@

TEST_TARGETS += native-test-pool_find_fast
