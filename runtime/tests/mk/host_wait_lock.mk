# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# native-test-host_wait_lock：取宿主锁、争用时登记安全等待（nvn_host_wait_lock.h，hle_nvn.c xq_lock 用；只用 pthread）：先放锁再撤销登记；负对照「拿到锁再撤销」必红
NATIVE_TEST_OWN += host_wait_lock
$(BUILD)/tests/t_host_wait_lock: graphics/nvn/tests/t_host_wait_lock.c graphics/nvn/gfx/nvn/nvn_host_wait_lock.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Igraphics/nvn/gfx/nvn -o $@ graphics/nvn/tests/t_host_wait_lock.c -lpthread
.PHONY: native-test-host_wait_lock
native-test-host_wait_lock: $(BUILD)/tests/t_host_wait_lock
	$(CC) $(CFLAGS) -Igraphics/nvn/gfx/nvn -DHWL_MUTANT_END_HOLDING -o $(BUILD)/tests/t_host_wait_lock_mutant graphics/nvn/tests/t_host_wait_lock.c -lpthread
	@if $(BUILD)/tests/t_host_wait_lock_mutant > $(BUILD)/tests/t_host_wait_lock_mutant.out 2>&1; then echo "✗ t_host_wait_lock：负对照（拿到锁再撤销登记）没红"; cat $(BUILD)/tests/t_host_wait_lock_mutant.out; exit 1; else grep "没过" $(BUILD)/tests/t_host_wait_lock_mutant.out | sed 's/^/  负对照应红：/'; fi
	$(BUILD)/tests/t_host_wait_lock
TEST_TARGETS += native-test-host_wait_lock
