NATIVE_TEST_OWN += sha256
.PHONY: native-test-sha256 runtime-sha256-test
native-test-sha256:
	python3 runtime/tests/sha256_test.py
runtime-sha256-test: native-test-sha256
TEST_TARGETS += native-test-sha256
