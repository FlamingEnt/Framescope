/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#define FS_RING_CAPACITY 8
#define FRAMESCOPE_IMPLEMENTATION
#include "framescope.h"
#include <stdio.h>
#include <stdlib.h>

static fs_atomic fixture_stop;

static void exercise(void) {
    int i;
    char unique[] = "named worker";
    for (i = 0; !fs_load(&fixture_stop); ++i) {
        if (i == 1) FS_THREAD(unique);
        FS_SCOPE("outer C") {
            FS_BEGIN("inner manual");
            FS_COUNTER("signed counter", -7);
            FS_MARKER("marker");
            FS_END();
        }
        FS_FRAME();
        for (unsigned burst = 0; burst < 40; ++burst) FS_MARKER("overflow");
        fs_sleep();
    }
}
#ifdef _WIN32
static DWORD WINAPI producer(void *arg) { (void)arg; exercise(); return 0; }
#else
static void *producer(void *arg) { (void)arg; exercise(); return 0; }
#endif

int main(int argc, char **argv) {
    fs_worker t[3];
    int quit;
    if (argc != 2) return 2;
    if (!fs_start("127.0.0.1", (unsigned short)strtoul(argv[1], 0, 10), "sdk integration")) return 3;
#ifdef _WIN32
    t[0] = CreateThread(0, 0, producer, 0, 0, 0);
    t[1] = CreateThread(0, 0, producer, 0, 0, 0);
    t[2] = CreateThread(0, 0, producer, 0, 0, 0);
    if (!t[0] || !t[1] || !t[2]) return 4;
#else
    if (pthread_create(&t[0], 0, producer, 0) != 0 ||
        pthread_create(&t[1], 0, producer, 0) != 0 ||
        pthread_create(&t[2], 0, producer, 0) != 0) return 4;
#endif
    /* Duration is controlled by the harness, not host timer granularity. */
    quit = getchar();
    fs_store(&fixture_stop, 1);
#ifdef _WIN32
    WaitForMultipleObjects(3, t, TRUE, INFINITE);
    CloseHandle(t[0]); CloseHandle(t[1]);
#else
    (void)pthread_join(t[0], 0);
    (void)pthread_join(t[1], 0);
    (void)pthread_join(t[2], 0);
#endif
    fs_stop();
    return quit == 'q' ? 0 : 5;
}
