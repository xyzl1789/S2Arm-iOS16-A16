// SPDX-License-Identifier: Apache-2.0
// 本文件须独立编译，确保唤醒者与等待者不属于同一编译单元。
#include "../../host/addr_wait.h"
void remote_wake_one(void *p) { addr_wake_one64(p); }
void remote_wake_all(void *p) { addr_wake_all64(p); }
