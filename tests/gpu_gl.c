/* SPDX-License-Identifier: Apache-2.0 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned emitted;
static uint64_t last_ns;
static void emit_gpu(const char *label, uint64_t duration) {
    if (strcmp(label, "OpenGL") != 0) abort();
    ++emitted;
    last_ns = duration;
}
#define FS_GPU_GL_EMIT(label, ns) emit_gpu(label, ns)
#include "framescope_gpu_gl.h"

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (0)
#ifdef _WIN32
#define FAKE_API __stdcall
#else
#define FAKE_API
#endif

enum {
    GL_VERSION_FAKE = 0x1F02, GL_TIMESTAMP_FAKE = 0x8E28,
    GL_QUERY_COUNTER_BITS_FAKE = 0x8864, GL_QUERY_RESULT_FAKE = 0x8866,
    GL_QUERY_RESULT_AVAILABLE_FAKE = 0x8867, GL_QUERY_BUFFER_BINDING_FAKE = 0x9193,
    GL_NUM_EXTENSIONS_FAKE = 0x821D
};
static const char *version = "4.6 Mock", *extra_extension;
static int bits = 64, query_buffer, bad_allocator, missing_result;
static unsigned ids_allocated, deleted, check_calls, result_calls, counter_calls;
static unsigned available, invalid_result_id;
static uint64_t ticks[64], stamp;
static int owner, other;
static const void *current;

static const unsigned char *FAKE_API string(unsigned key) {
    if (key != GL_VERSION_FAKE) abort();
    return (const unsigned char *)version;
}
static const unsigned char *FAKE_API stringi(unsigned key, unsigned index) {
    if (key != 0x1F03 || index != 0) abort();
    return (const unsigned char *)extra_extension;
}
static void FAKE_API integer(unsigned key, int *value) {
    if (key == GL_QUERY_BUFFER_BINDING_FAKE) *value = query_buffer;
    else if (key == GL_NUM_EXTENSIONS_FAKE) *value = extra_extension ? 1 : 0;
    else abort();
}
static void FAKE_API get_query(unsigned target, unsigned key, int *value) {
    if (target != GL_TIMESTAMP_FAKE || key != GL_QUERY_COUNTER_BITS_FAKE) abort();
    *value = bits;
}
static void FAKE_API generate(int count, unsigned *ids) {
    int i;
    ids_allocated = (unsigned)count;
    for (i = 0; i < count - bad_allocator; ++i) ids[i] = (unsigned)i + 1;
}
static void FAKE_API destroy(int count, const unsigned *ids) {
    int i;
    for (i = 0; i < count; ++i) if (ids[i]) ++deleted;
}
static void FAKE_API timestamp(unsigned id, unsigned target) {
    if (target != GL_TIMESTAMP_FAKE || id > ids_allocated || id >= 64 || id < 1) abort();
    ++counter_calls;
    stamp += 100;
    ticks[id] = stamp;
}
static void FAKE_API query_is_ready(unsigned id, unsigned key, unsigned *result) {
    if (query_buffer || key != GL_QUERY_RESULT_AVAILABLE_FAKE || id == 0) abort();
    ++check_calls;
    *result = available;
}
static void FAKE_API result64(unsigned id, unsigned key, uint64_t *ns) {
    if (query_buffer || key != GL_QUERY_RESULT_FAKE || id == 0 || !available) abort();
    ++result_calls;
    if (id != invalid_result_id) *ns = ticks[id];
}
static const void *get_context(void *user) {
    if (user != &owner) abort();
    return current;
}
static fs_gpu_gl_proc load(const char *name, void *user) {
    if (user != &owner) abort();
    if (strcmp(name, "glGetString") == 0) return (fs_gpu_gl_proc)string;
    if (strcmp(name, "glGetStringi") == 0) return (fs_gpu_gl_proc)stringi;
    if (strcmp(name, "glGetIntegerv") == 0) return (fs_gpu_gl_proc)integer;
    if (strcmp(name, "glGetQueryiv") == 0) return (fs_gpu_gl_proc)get_query;
    if (strcmp(name, "glGenQueries") == 0) return (fs_gpu_gl_proc)generate;
    if (strcmp(name, "glDeleteQueries") == 0) return (fs_gpu_gl_proc)destroy;
    if (strcmp(name, "glQueryCounter") == 0) return (fs_gpu_gl_proc)timestamp;
    if (strcmp(name, "glGetQueryObjectuiv") == 0) return (fs_gpu_gl_proc)query_is_ready;
    if (strcmp(name, "glGetQueryObjectui64v") == 0 && !missing_result) return (fs_gpu_gl_proc)result64;
    return 0;
}

int main(void) {
    fs_gpu_gl_timer t = {0};
    unsigned i;
    CHECK(!fs_gpu_gl_init(&t, load, get_context, &owner));
    current = &owner;
    version = "OpenGL ES 3.2 Mock";
    CHECK(!fs_gpu_gl_init(&t, load, get_context, &owner));
    version = "3.2 Mock";
    CHECK(!fs_gpu_gl_init(&t, load, get_context, &owner));
    version = "4.6 Mock";
    bits = 0;
    CHECK(!fs_gpu_gl_init(&t, load, get_context, &owner));
    bits = 64;
    missing_result = 1;
    CHECK(!fs_gpu_gl_init(&t, load, get_context, &owner));
    missing_result = 0;
    bad_allocator = 1;
    CHECK(!fs_gpu_gl_init(&t, load, get_context, &owner));
    CHECK(deleted == 2 * FS_GPU_GL_SLOTS - 1);
    bad_allocator = 0;
    CHECK(fs_gpu_gl_init(&t, load, get_context, &owner));
    CHECK(!fs_gpu_gl_init(&t, load, get_context, &owner));
    CHECK(!fs_gpu_gl_end(&t));
    CHECK(fs_gpu_gl_begin(&t));
    CHECK(!fs_gpu_gl_begin(&t));
    current = &other;
    CHECK(!fs_gpu_gl_end(&t));
    CHECK(!fs_gpu_gl_destroy(&t));
    CHECK(fs_gpu_gl_poll(&t) == 0);
    current = &owner;
    CHECK(fs_gpu_gl_end(&t));
    CHECK(fs_gpu_gl_poll(&t) == 0);
    CHECK(emitted == 0 && result_calls == 0 && check_calls == 1);
    available = 1;
    query_buffer = 1;
    CHECK(fs_gpu_gl_poll(&t) == 0 && check_calls == 1);
    query_buffer = 0;
    CHECK(fs_gpu_gl_poll(&t) == 1 && emitted == 1 && last_ns == 100);
    available = 0;
    for (i = 0; i < FS_GPU_GL_SLOTS; ++i) {
        CHECK(fs_gpu_gl_begin(&t));
        CHECK(fs_gpu_gl_end(&t));
    }
    CHECK(!fs_gpu_gl_begin(&t));
    CHECK(counter_calls == 2 * FS_GPU_GL_SLOTS + 2);
    available = 1;
    ticks[2] = ticks[1] - 1;
    ticks[4] = ticks[3] + UINT64_C(4294967296);
    ticks[6] = ticks[5];
    CHECK(fs_gpu_gl_poll(&t) == FS_GPU_GL_SLOTS - 3);
    CHECK(emitted == FS_GPU_GL_SLOTS - 2);
    CHECK(fs_gpu_gl_begin(&t) && fs_gpu_gl_end(&t));
    CHECK(fs_gpu_gl_poll(&t) == 1);
    CHECK(fs_gpu_gl_destroy(&t));
    CHECK(deleted == 4 * FS_GPU_GL_SLOTS - 1);
    CHECK(!fs_gpu_gl_begin(&t));

    version = "4.3 Mock";
    extra_extension = "GL_ARB_query_buffer_object";
    CHECK(fs_gpu_gl_init(&t, load, get_context, &owner));
    CHECK(fs_gpu_gl_begin(&t) && fs_gpu_gl_end(&t));
    query_buffer = 1;
    CHECK(fs_gpu_gl_poll(&t) == 0);
    query_buffer = 0;
    CHECK(fs_gpu_gl_poll(&t) == 1);
    CHECK(fs_gpu_gl_begin(&t) && fs_gpu_gl_end(&t));
    invalid_result_id = 3;
    CHECK(fs_gpu_gl_poll(&t) == 0);
    CHECK(fs_gpu_gl_destroy(&t));
    puts("OpenGL timer adapter fake driver checks passed");
    return 0;
}
