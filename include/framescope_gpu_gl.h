/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Optional application-side OpenGL GPU timer (desktop GL 3.3 or newer).
 * Include after the application's FrameScope SDK setup. No OpenGL headers,
 * link libraries, allocations, or extra thread are needed by this adapter.
 * See docs/design/gpu-gl.md for lifecycle, limits and time semantics.
 */
#ifndef FRAMESCOPE_GPU_GL_H_INCLUDED
#define FRAMESCOPE_GPU_GL_H_INCLUDED
#include "framescope.h"
#include <stdint.h>
#include <string.h>

#ifndef FS_GPU_GL_SLOTS
#define FS_GPU_GL_SLOTS 8
#endif
#if FS_GPU_GL_SLOTS < 1 || FS_GPU_GL_SLOTS > 64
#error "FS_GPU_GL_SLOTS must be 1..64 (use the same value in every translation unit)"
#endif

#if defined(_WIN32)
#define FS_GPU_GL_API __stdcall
#else
#define FS_GPU_GL_API
#endif

typedef void (FS_GPU_GL_API *fs_gpu_gl_proc)(void);
/* Return a resolved function pointer, or null. User data belongs to the app. */
typedef fs_gpu_gl_proc (*fs_gpu_gl_load_proc)(const char *name, void *user);
/* Return a stable, unique identity for the current context, or null. */
typedef const void *(*fs_gpu_gl_current_context)(void *user);

typedef const unsigned char *(FS_GPU_GL_API *fs_gpu_gl_string_fn)(unsigned);
typedef const unsigned char *(FS_GPU_GL_API *fs_gpu_gl_stringi_fn)(unsigned, unsigned);
typedef void (FS_GPU_GL_API *fs_gpu_gl_integer_fn)(unsigned, int *);
typedef void (FS_GPU_GL_API *fs_gpu_gl_query_fn)(unsigned, unsigned, int *);
typedef void (FS_GPU_GL_API *fs_gpu_gl_gen_fn)(int, unsigned *);
typedef void (FS_GPU_GL_API *fs_gpu_gl_delete_fn)(int, const unsigned *);
typedef void (FS_GPU_GL_API *fs_gpu_gl_counter_fn)(unsigned, unsigned);
typedef void (FS_GPU_GL_API *fs_gpu_gl_uiv_fn)(unsigned, unsigned, unsigned *);
typedef void (FS_GPU_GL_API *fs_gpu_gl_ui64v_fn)(unsigned, unsigned, uint64_t *);

typedef struct fs_gpu_gl_timer {
    const void *owner;
    void *user;
    fs_gpu_gl_current_context current;
    fs_gpu_gl_integer_fn integer;
    fs_gpu_gl_delete_fn delete_queries;
    fs_gpu_gl_counter_fn query_counter;
    fs_gpu_gl_uiv_fn get_available;
    fs_gpu_gl_ui64v_fn get_result;
    unsigned ids[2 * FS_GPU_GL_SLOTS];
    unsigned head, pending;
    unsigned counter_bits;
    int active, has_query_buffer;
} fs_gpu_gl_timer;

static inline int fs_gpu_gl_owns_current(const fs_gpu_gl_timer *timer) {
    return timer && timer->owner && timer->current(timer->user) == timer->owner;
}

/* Only use after the original context has been destroyed or irrecoverably lost.
 * No GL calls are made. Then zero-state initialization may be attempted again. */
static inline void fs_gpu_gl_abandon(fs_gpu_gl_timer *timer) {
    if (timer) memset(timer, 0, sizeof(*timer));
}

#ifndef FRAMESCOPE_DISABLED
enum {
    fs_gpu_gl_version = 0x1F02,
    fs_gpu_gl_extensions = 0x1F03,
    fs_gpu_gl_num_extensions = 0x821D,
    fs_gpu_gl_timestamp = 0x8E28,
    fs_gpu_gl_counter_bits = 0x8864,
    fs_gpu_gl_result = 0x8866,
    fs_gpu_gl_available = 0x8867,
    fs_gpu_gl_query_buffer_binding = 0x9193
};

/* GL_VERSION for desktop OpenGL starts with a major/minor decimal pair. */
static inline int fs_gpu_gl_parse_version(const unsigned char *s, unsigned *major,
                                          unsigned *minor) {
    if (!s || *s < '0' || *s > '9') return 0;
    *major = *minor = 0;
    do {
        if (*major > 999) return 0;
        *major = *major * 10 + (*s++ - '0');
    } while (*s >= '0' && *s <= '9');
    if (*s++ != '.' || *s < '0' || *s > '9') return 0;
    do {
        if (*minor > 999) return 0;
        *minor = *minor * 10 + (*s++ - '0');
    } while (*s >= '0' && *s <= '9');
    return 1;
}
#endif

/* Zero-initialize *timer first. Returns one on success, zero if unavailable. */
static inline int fs_gpu_gl_init(fs_gpu_gl_timer *timer, fs_gpu_gl_load_proc load,
                                fs_gpu_gl_current_context current, void *user) {
#ifndef FRAMESCOPE_DISABLED
    fs_gpu_gl_string_fn string;
    fs_gpu_gl_stringi_fn stringi;
    fs_gpu_gl_query_fn query;
    fs_gpu_gl_gen_fn gen;
    const void *owner;
    unsigned major, minor, i;
    int bits = 0;
    if (!timer || timer->owner || !load || !current || !(owner = current(user))) return 0;
    string = (fs_gpu_gl_string_fn)load("glGetString", user);
    if (!string || !fs_gpu_gl_parse_version(string(fs_gpu_gl_version), &major, &minor) ||
        major < 3 || (major == 3 && minor < 3)) return 0;
    stringi = (fs_gpu_gl_stringi_fn)load("glGetStringi", user);
    query = (fs_gpu_gl_query_fn)load("glGetQueryiv", user);
    gen = (fs_gpu_gl_gen_fn)load("glGenQueries", user);
    timer->integer = (fs_gpu_gl_integer_fn)load("glGetIntegerv", user);
    timer->delete_queries = (fs_gpu_gl_delete_fn)load("glDeleteQueries", user);
    timer->query_counter = (fs_gpu_gl_counter_fn)load("glQueryCounter", user);
    timer->get_available = (fs_gpu_gl_uiv_fn)load("glGetQueryObjectuiv", user);
    timer->get_result = (fs_gpu_gl_ui64v_fn)load("glGetQueryObjectui64v", user);
    if (!stringi || !query || !gen || !timer->integer || !timer->delete_queries ||
        !timer->query_counter || !timer->get_available || !timer->get_result) {
        fs_gpu_gl_abandon(timer);
        return 0;
    }
    query(fs_gpu_gl_timestamp, fs_gpu_gl_counter_bits, &bits);
    if (bits < 30 || bits > 64) {
        fs_gpu_gl_abandon(timer);
        return 0;
    }
    timer->has_query_buffer = major > 4 || (major == 4 && minor >= 4);
    if (!timer->has_query_buffer) {
        int extension_count = 0;
        timer->integer(fs_gpu_gl_num_extensions, &extension_count);
        for (i = 0; i < (unsigned)(extension_count > 0 ? extension_count : 0); ++i) {
            const unsigned char *extension = stringi(fs_gpu_gl_extensions, i);
            if (extension && (!strcmp((const char *)extension, "GL_ARB_query_buffer_object") ||
                              !strcmp((const char *)extension, "GL_AMD_query_buffer_object"))) {
                timer->has_query_buffer = 1;
                break;
            }
        }
    }
    gen(2 * FS_GPU_GL_SLOTS, timer->ids);
    for (i = 0; i < 2 * FS_GPU_GL_SLOTS; ++i) {
        if (!timer->ids[i]) {
            timer->delete_queries(2 * FS_GPU_GL_SLOTS, timer->ids);
            fs_gpu_gl_abandon(timer);
            return 0;
        }
    }
    timer->owner = owner;
    timer->user = user;
    timer->current = current;
    timer->counter_bits = (unsigned)bits;
    return 1;
#else
    (void)timer; (void)load; (void)current; (void)user;
    return 0;
#endif
}

/* These calls are render-thread-only. No nesting. Match end only to a
 * successful begin; a full queue intentionally skips this measurement. */
static inline int fs_gpu_gl_begin(fs_gpu_gl_timer *timer) {
#ifndef FRAMESCOPE_DISABLED
    unsigned slot;
    if (!fs_gpu_gl_owns_current(timer) || timer->active || timer->pending == FS_GPU_GL_SLOTS)
        return 0;
    slot = (timer->head + timer->pending) % FS_GPU_GL_SLOTS;
    timer->query_counter(timer->ids[2 * slot], fs_gpu_gl_timestamp);
    timer->active = 1;
    return 1;
#else
    (void)timer;
    return 0;
#endif
}
static inline int fs_gpu_gl_end(fs_gpu_gl_timer *timer) {
#ifndef FRAMESCOPE_DISABLED
    unsigned slot;
    if (!fs_gpu_gl_owns_current(timer) || !timer->active) return 0;
    slot = (timer->head + timer->pending) % FS_GPU_GL_SLOTS;
    timer->query_counter(timer->ids[2 * slot + 1], fs_gpu_gl_timestamp);
    timer->active = 0;
    ++timer->pending;
    return 1;
#else
    (void)timer;
    return 0;
#endif
}

#ifndef FS_GPU_GL_EMIT
#define FS_GPU_GL_EMIT(name, ns) FS_GPU_FRAME(name, ns)
#define FS_GPU_GL_UNDEF_EMIT
#endif
/* Poll the oldest completed pair; no spin, flush or blocking result reads.
 * Returns the count of valid samples submitted to FrameScope this poll. */
static inline unsigned fs_gpu_gl_poll(fs_gpu_gl_timer *timer) {
#ifndef FRAMESCOPE_DISABLED
    unsigned submitted = 0;
    if (!fs_gpu_gl_owns_current(timer) || !timer->pending) return 0;
    if (timer->has_query_buffer) {
        int binding = 0;
        timer->integer(fs_gpu_gl_query_buffer_binding, &binding);
        if (binding != 0) return 0;
    }
    while (timer->pending) {
        const unsigned *pair = &timer->ids[2 * timer->head];
        unsigned available = 0;
        uint64_t start = UINT64_MAX, finish = UINT64_MAX;
        timer->get_available(pair[1], fs_gpu_gl_available, &available);
        if (!available) break;
        /* A ready end timestamp implies earlier issued timestamp queries are ready. */
        timer->get_result(pair[0], fs_gpu_gl_result, &start);
        timer->get_result(pair[1], fs_gpu_gl_result, &finish);
        if (finish != UINT64_MAX && finish > start && finish - start <= UINT32_MAX &&
            (timer->counter_bits == 64 || (finish >> timer->counter_bits) == 0)) {
            FS_GPU_GL_EMIT("OpenGL", finish - start);
            ++submitted;
        }
        timer->head = (timer->head + 1) % FS_GPU_GL_SLOTS;
        --timer->pending;
    }
    return submitted;
#else
    (void)timer;
    return 0;
#endif
}
#ifdef FS_GPU_GL_UNDEF_EMIT
#undef FS_GPU_GL_EMIT
#undef FS_GPU_GL_UNDEF_EMIT
#endif

/* Delete pending queries without waiting for results. A wrong-context call
 * returns zero without changing state so destruction can be retried. */
static inline int fs_gpu_gl_destroy(fs_gpu_gl_timer *timer) {
#ifndef FRAMESCOPE_DISABLED
    if (!timer) return 0;
    if (!timer->owner) return 1;
    if (!fs_gpu_gl_owns_current(timer)) return 0;
    timer->delete_queries(2 * FS_GPU_GL_SLOTS, timer->ids);
    fs_gpu_gl_abandon(timer);
    return 1;
#else
    return timer != 0;
#endif
}
#undef FS_GPU_GL_API
#endif /* FRAMESCOPE_GPU_GL_H_INCLUDED */
