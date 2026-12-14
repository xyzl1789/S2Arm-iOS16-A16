// Exercise the streaming API with real capability detection or the same CPU without SHA2.
#include "../src/s2a_sha256.h"
#include <string.h>

static unsigned probes;
static int hide_sha2;
void sha_test_hide_sha2(void) { hide_sha2 = 1; }
unsigned sha_test_probes(void) { return probes; }

#if defined(__aarch64__) && defined(__APPLE__)
#include <sys/types.h>
#include <sys/sysctl.h>
int sha_test_hardware(void) {
    int value = 0;
    size_t size = sizeof value;
    return !sysctlbyname("hw.optional.arm.FEAT_SHA256", &value, &size, NULL, 0) && value != 0;
}
int sha_test_sysctlbyname(const char *name, void *value, size_t *size, void *new_value, size_t new_size) {
    int rc = sysctlbyname(name, value, size, new_value, new_size);
    if (!strcmp(name, "hw.optional.arm.FEAT_SHA256")) {
        ++probes;
        if (!rc && hide_sha2 && value) memset(value, 0, *size);
    }
    return rc;
}
#elif defined(__aarch64__) && defined(__linux__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
int sha_test_hardware(void) { return (getauxval(AT_HWCAP) & HWCAP_SHA2) != 0; }
unsigned long sha_test_getauxval(unsigned long type) {
    unsigned long value = getauxval(type);
    if (type == AT_HWCAP) { ++probes; if (hide_sha2) value &= ~HWCAP_SHA2; }
    return value;
}
#endif

void sha_test_digest(const uint8_t *data, size_t n, size_t chunk, unsigned repeat, uint8_t out[32]) {
    while (repeat--) {
        s2a_sha256 ctx;
        s2a_sha256_init(&ctx);
        s2a_sha256_update(&ctx, NULL, 0);
        for (size_t i = 0; i < n;) {
            size_t take = n - i < chunk ? n - i : chunk;
            s2a_sha256_update(&ctx, data + i, take);
            i += take;
        }
        s2a_sha256_final(&ctx, out);
    }
}
