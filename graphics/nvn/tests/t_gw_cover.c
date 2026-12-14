// Query the same ascending pages with the original per-query scan and the replay cursor.
#include "rp_gw_cover.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t checks;

static int full_scan(const struct gpu_write *writes, int count, int mirror, uint64_t lo, uint64_t hi) {
    while (lo < hi) {
        uint64_t end = lo;
        for (int i = 0; i < count; i++) {
            const struct gpu_write *w = &writes[i];
            if (w->mi == mirror && w->off <= lo && w->off + w->len > end) end = w->off + w->len;
        }
        if (lo == end) return 0;
        lo = end;
    }
    return 1;
}

static void check_pages(const struct gpu_write *writes, int count, int mi, uint64_t first,
                        uint64_t limit, uint64_t page, uint64_t step) {
    struct gw_cursor cursor = {0};
    for (uint64_t lo = first; lo < limit; lo += step) {
        const uint64_t hi = limit - lo < page ? limit : lo + page;
        int expected = full_scan(writes, count, mi, lo, hi);
        // sync_run may probe a boundary page twice when switching from upload to skip.
        for (int probe = 0; probe < 2; probe++) {
            checks++;
            if (gw_covers(&cursor, writes, count, mi, lo, hi) != expected) {
                fprintf(stderr, "✗ t_gw_cover：coverage differs on mirror %d [%" PRIu64 ",%" PRIu64 ") expected %d\n",
                        mi, lo, hi, expected);
                exit(1);
            }
        }
    }
}

enum { SPACE = 5, WRITES = 3 };
static void enumerate(struct gpu_write *writes, int count) {
    for (int mi = 0; mi < 2; mi++) {
        for (unsigned page = 1; page <= SPACE; page++) {
            for (unsigned start = 0; start < page; start++) {
                check_pages(writes, count, mi, start, SPACE, page, page);
                check_pages(writes, count, mi, start, SPACE, page, 2 * page);
            }
        }
    }
    if (count == WRITES) return;
    for (unsigned mi = 0; mi < 2; mi++) {
        for (unsigned lo = 0; lo < SPACE; lo++) {
            for (unsigned hi = lo + 1; hi <= SPACE; hi++) {
                writes[count] = (struct gpu_write){.mi = mi, .off = lo, .len = hi - lo};
                enumerate(writes, count + 1);
            }
        }
    }
}

int main(void) {
    struct gpu_write small[WRITES];
    enumerate(small, 0);

    // A one-byte gap straddles a page boundary. The other mirror cannot fill it.
    // While landing, the full registration remains owned, even for a shorter writeback.
    struct gpu_write writes[] = {
        {.mi = 0, .off = 0, .len = 4095, .landing = 1, .copy_len = 128},
        {.mi = 1, .off = 4095, .len = 1},
        {.mi = 0, .off = 4096, .len = 8192},
        {.mi = 0, .off = 12288, .len = 4096},
    };
    check_pages(writes, 4, 0, 0, 4095, 4095, 4095);
    for (int mi = 0; mi < 2; mi++) {
        check_pages(writes, 4, mi, 0, 16384, 4096, 4096);
        check_pages(writes, 4, mi, 1, 16383, 4096, 4096);
    }
    // Landing removes the registration by replacing it with the last element.
    // The next resolve starts a new cursor over this new table.
    writes[0] = writes[3];
    check_pages(writes, 3, 0, 0, 16384, 4096, 4096);
    printf("✓ t_gw_cover：mirror coverage: %" PRIu64 " queries matched full scan\n", checks);
    return 0;
}
