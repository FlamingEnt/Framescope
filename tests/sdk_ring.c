/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#define FRAMESCOPE_IMPLEMENTATION
#define FS_RING_CAPACITY 4
#include "framescope.h"
#include <stdio.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "check failed: %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
int main(void) {
    fs_ring r = {0};
    fs_event e;
    int i, round;
    for (round = 0; round < 3; ++round) {
        for (i = 0; i < 4; ++i) CHECK(fs_ring_push(&r, (uint64_t)(i + round * 4), i - 1, 2, 4, (uint32_t)(i + round * 4)));
        CHECK(!fs_ring_push(&r, 99, 0, 0, 2, 99));
        for (i = 0; i < 4; ++i) {
            CHECK(fs_ring_pop(&r, &e));
            CHECK(e.tick == (uint64_t)(i + round * 4) && e.value == i - 1 && e.site == 2 && e.kind == 4 && e.seq == e.tick);
        }
        CHECK(!fs_ring_pop(&r, &e));
    }
    fs_store(&r.write_at, UINT32_MAX - 1);
    fs_store(&r.read_at, UINT32_MAX - 1);
    for (i = 0; i < 4; ++i) CHECK(fs_ring_push(&r, (uint64_t)i, i, 0, 3, (uint32_t)i));
    CHECK(!fs_ring_push(&r, 99, 0, 0, 3, 99));
    for (i = 0; i < 4; ++i) CHECK(fs_ring_pop(&r, &e) && e.tick == (uint64_t)i);
    CHECK(!fs_ring_pop(&r, &e));
    return 0;
}
