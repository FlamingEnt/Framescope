/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#define FRAMESCOPE_IMPLEMENTATION
#include "framescope.h"
#include <stdio.h>

#define SAMPLE_ATTEMPTS 100000u
static fs_ring ring;
int main(void) {
    uint32_t i;
    uint64_t start, ticks, now;
    fs_event event;
    volatile uint32_t baseline_sink = 0;
#ifdef _WIN32
    if (!QueryPerformanceFrequency(&fs_frequency)) return 1;
#endif
    start = fs_tick();
    for (i = 0; i < SAMPLE_ATTEMPTS; ++i) baseline_sink = i;
    ticks = fs_tick() - start;
    start = fs_tick();
    for (i = 0; i < SAMPLE_ATTEMPTS; ++i) {
        if (!fs_ring_push(&ring, fs_tick(), 0, 0, 3, i) || !fs_ring_pop(&ring, &event) || event.seq != i)
            return 1;
        baseline_sink = i;
    }
    now = fs_tick();
    if (now < start || baseline_sink != SAMPLE_ATTEMPTS - 1) return 1;
    printf("Instrumented ring smoke: timestamp + push + pop %.1f ns/iteration; loop baseline %.1f ns/iteration (informational)\n",
           (double)(now - start) / SAMPLE_ATTEMPTS, (double)ticks / SAMPLE_ATTEMPTS);
    return 0;
}
