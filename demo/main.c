/* SPDX-License-Identifier: Apache-2.0 */
#include "framescope.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HANDLE demo_thread;
#define THREAD_RESULT DWORD WINAPI
#define THREAD_EXIT 0
static void sleep_ms(unsigned n) { Sleep(n); }
#else
#include <pthread.h>
#include <time.h>
typedef pthread_t demo_thread;
#define THREAD_RESULT void *
#define THREAD_EXIT NULL
static void sleep_ms(unsigned n) {
    struct timespec t;
    t.tv_sec = (time_t)(n / 1000);
    t.tv_nsec = (long)(n % 1000) * 1000000L;
    while (nanosleep(&t, &t) && errno == EINTR) {}
}
#endif

struct work {
    const char *name;
    unsigned frames;
    unsigned phase;
};

static THREAD_RESULT run_worker(void *opaque) {
    const struct work *w = (const struct work *)opaque;
    unsigned i;
    FS_THREAD(w->name);
    for (i = 0; i < w->frames; ++i) {
        switch (w->phase) {
            case 1: FS_BEGIN("Render"); break;
            case 2: FS_BEGIN("Simulate physics"); break;
            case 3: FS_BEGIN("Streaming jobs"); break;
            default: FS_BEGIN("Animation jobs"); break;
        }
        FS_SCOPE("Prepare") { sleep_ms(1 + (i + w->phase) % 3); }
        FS_SCOPE("Execute") {
            if (i % 97 == 25 + w->phase) {
                FS_MARKER("Worker spike");
                sleep_ms(18);
            } else {
                sleep_ms(2 + (i * 3 + w->phase) % 5);
            }
        }
        FS_COUNTER("Jobs", 10 + (i * 11 + w->phase) % 100);
        FS_END();
        sleep_ms(7 + w->phase);
    }
    return THREAD_EXIT;
}

static int launch(demo_thread *thread, struct work *work) {
#ifdef _WIN32
    *thread = CreateThread(NULL, 0, run_worker, work, 0, NULL);
    return *thread != NULL;
#else
    return pthread_create(thread, NULL, run_worker, work) == 0;
#endif
}
static void join_worker(demo_thread thread) {
#ifdef _WIN32
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
#else
    pthread_join(thread, NULL);
#endif
}
static int parse_number(const char *s, unsigned *out, unsigned max) {
    char *end;
    unsigned long n;
    if (s[0] < '0' || s[0] > '9') return 0;
    errno = 0;
    n = strtoul(s, &end, 10);
    if (errno || *end || !n || n > max) return 0;
    *out = (unsigned)n;
    return 1;
}
int main(int argc, char **argv) {
    unsigned frames = 600, port = 4711, i, started = 0;
    struct work work[4] = {
        {"Rendering", 0, 1}, {"Physics", 0, 2},
        {"Worker A", 0, 3}, {"Worker B", 0, 4}
    };
    demo_thread threads[4];
    int arg;
    for (arg = 1; arg < argc; ++arg) {
        if (!strcmp(argv[arg], "--frames") && arg + 1 < argc) {
            if (parse_number(argv[++arg], &frames, 100000)) continue;
        } else if (!strcmp(argv[arg], "--port") && arg + 1 < argc) {
            if (parse_number(argv[++arg], &port, 65535)) continue;
        }
        fprintf(stderr, "Usage: %s [--frames 1..100000] [--port 1..65535]\n", argv[0]);
        return 2;
    }
    if (!fs_start("127.0.0.1", (unsigned short)port, "FrameScope Engine Demo")) {
        fputs("Cannot start FrameScope collector\n", stderr);
        return 1;
    }
    for (i = 0; i < 4; ++i) {
        work[i].frames = frames;
        if (!launch(&threads[i], &work[i])) break;
        ++started;
    }
    if (started != 4) {
        for (i = 0; i < started; ++i) join_worker(threads[i]);
        fs_stop();
        fputs("Cannot launch all worker threads\n", stderr);
        return 1;
    }
    FS_THREAD("Game");
    for (i = 0; i < frames; ++i) {
        FS_FRAME();
        FS_SCOPE("Game frame") {
            FS_SCOPE("Input") { sleep_ms(1); }
            FS_SCOPE("Update world") {
                FS_SCOPE("AI") { sleep_ms(1 + (i * 7) % 4); }
                FS_SCOPE("Gameplay") { sleep_ms(2 + i % 4); }
            }
            if (i % 83 == 14) {
                FS_MARKER("Asset streaming spike");
                FS_SCOPE("Load asset") { sleep_ms(30); }
            }
            FS_COUNTER("Entities", 160 + i % 89);
            FS_COUNTER("Pending jobs", 3 + (i * 13) % 32);
            sleep_ms(6 + i % 3);
        }
    }
    FS_FRAME();
    for (i = 0; i < started; ++i) join_worker(threads[i]);
    sleep_ms(100); /* give the collector one final interval to send buffered events */
    fs_stop();
    printf("Simulated %u frames on loopback port %u\n", frames, port);
    return 0;
}
