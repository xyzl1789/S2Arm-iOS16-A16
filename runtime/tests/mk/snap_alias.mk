# native-test-snap_alias：即时存档读游戏内存走只读别名（runtime/src/snapalias.h，D-KNAN）：不可访问的原页经别名读对、原页权限不动；扫描后被设成不可访问的页压缩时照样读对；负对照直接读被信号杀
NATIVE_TEST_OWN += snap_alias
ifeq ($(S2A_UNAME),Darwin)
.PHONY: native-test-snap_alias
native-test-snap_alias:
	@mkdir -p $(BUILD)/tests
	$(CC) $(CFLAGS) -o $(BUILD)/tests/t_snap_alias runtime/tests/t_snap_alias.c
	$(BUILD)/tests/t_snap_alias
TEST_TARGETS += native-test-snap_alias
endif
