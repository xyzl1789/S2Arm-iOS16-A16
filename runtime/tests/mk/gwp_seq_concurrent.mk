# native-test-gwp_seq_concurrent：缓冲池第一段无锁快照的宿主并发夹具（t_gwp_seq_concurrent.c 直接包含生产 rp_buf.c）。
#   编法与 gwp_seq_mutation_test.py 的变异体共用一份（--concurrent-only 只跑生产源这一份 + 奇数快照 / 栅栏负对照）；整套变异在 android/test.sh 另跑。
NATIVE_TEST_OWN += gwp_seq_concurrent
.PHONY: native-test-gwp_seq_concurrent
native-test-gwp_seq_concurrent:
	CC="$(CC)" python3 graphics/nvn/tests/gwp_seq_mutation_test.py --concurrent-only

TEST_TARGETS += native-test-gwp_seq_concurrent
