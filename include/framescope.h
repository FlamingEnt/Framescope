/* SPDX-License-Identifier: Apache-2.0 */
/*
 * FrameScope SDK: define FRAMESCOPE_IMPLEMENTATION in exactly one translation
 * unit. Define FRAMESCOPE_DISABLED everywhere to compile out instrumentation.
 * In strict POSIX builds define _POSIX_C_SOURCE=200809L in the build flags.
 */
#ifndef FRAMESCOPE_H_INCLUDED
#define FRAMESCOPE_H_INCLUDED
#ifdef FRAMESCOPE_DISABLED
#define fs_start(host, port, name) (1)
#define fs_stop() ((void)0)
#define FS_BEGIN(name) ((void)0)
#define FS_END() ((void)0)
#ifdef __cplusplus
#define FS_SCOPE(name) ((void)0)
#else
#define FS_SCOPE(name) for (int fs_scope_disabled_ = 1; fs_scope_disabled_; fs_scope_disabled_ = 0)
#endif
#define FS_FRAME() ((void)0)
#define FS_GPU_FRAME(name, duration_ns) ((void)0)
#define FS_THREAD(name) ((void)0)
#define FS_COUNTER(name, value) ((void)0)
#define FS_MARKER(name) ((void)0)
#else
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct fs_site {
    uint32_t id;
    const char *file;
    uint32_t line;
} fs_site;
int fs_start(const char *host, unsigned short port, const char *session_name);
void fs_stop(void);
void fs_gpu_frame(fs_site *site, const char *name, uint64_t duration_ns);
int fs_emit(fs_site *site, const char *name, unsigned char kind, int32_t value);
int fs_scope_begin(const char *file, uint32_t line, const char *name);
void fs_set_thread_name(const char *name);
#ifdef __cplusplus
}
#endif
#define FS_JOIN_I(a,b) a##b
#define FS_JOIN(a,b) FS_JOIN_I(a,b)
#define FS_SITE_INIT {0, __FILE__, __LINE__}
#define FS_NAMED(name, kind, value) do { static fs_site fs_event_site = FS_SITE_INIT; (void)fs_emit(&fs_event_site, (name), (kind), (int32_t)(value)); } while (0)
#define FS_BEGIN(name) FS_NAMED(name, 1, 0)
#define FS_END() ((void)fs_emit(0, 0, 2, 0))
#define FS_FRAME() ((void)fs_emit(0, 0, 3, 0))
#define FS_COUNTER(name, value) FS_NAMED(name, 4, value)
#define FS_GPU_FRAME(name, duration_ns) do { static fs_site fs_gpu_site = FS_SITE_INIT; fs_gpu_frame(&fs_gpu_site, (name), (uint64_t)(duration_ns)); } while (0)
#define FS_MARKER(name) FS_NAMED(name, 5, 0)
#define FS_THREAD(name) fs_set_thread_name(name)
#ifdef __cplusplus
namespace framescope_detail {
class Scope {
public:
    Scope(fs_site *site, const char *name) : active_(fs_emit(site, name, 1, 0) != 0) {}
    ~Scope() { if (active_) FS_END(); }
private:
    bool active_;
    Scope(const Scope &);
    Scope &operator=(const Scope &);
};
}
#define FS_SCOPE(name) static fs_site FS_JOIN(fs_scope_site_,__LINE__) = FS_SITE_INIT; ::framescope_detail::Scope FS_JOIN(fs_scope_,__LINE__)(&FS_JOIN(fs_scope_site_,__LINE__), (name))
#else
/* A C99 for initializer cannot declare a block-static object. The scope helper
 * interns the file/line/callsite once by identity, then caches it per thread. */
#define FS_SCOPE(name) \
    for (int fs_scope_state_ = 1 + fs_scope_begin(__FILE__, __LINE__, (name)); \
         fs_scope_state_ != 0; \
         (void)(fs_scope_state_ == 2 ? fs_emit(0, 0, 2, 0) : 0), fs_scope_state_ = 0)
#endif
#endif
#endif

#if defined(FRAMESCOPE_IMPLEMENTATION) && !defined(FRAMESCOPE_DISABLED) && !defined(FRAMESCOPE_IMPL_INCLUDED)
#define FRAMESCOPE_IMPL_INCLUDED
#include <stddef.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#define FS_TLS __declspec(thread)
typedef SOCKET fs_socket;
#define FS_BAD_SOCKET INVALID_SOCKET
#define fs_socket_close closesocket
typedef HANDLE fs_worker;
typedef volatile LONG fs_atomic;
static SRWLOCK fs_meta_lock = SRWLOCK_INIT;
static void fs_lock(void) { AcquireSRWLockExclusive(&fs_meta_lock); }
static void fs_unlock(void) { ReleaseSRWLockExclusive(&fs_meta_lock); }
static uint32_t fs_load(const fs_atomic *p) { return (uint32_t)InterlockedCompareExchange((fs_atomic *)p, 0, 0); }
static void fs_store(fs_atomic *p, uint32_t v) { (void)InterlockedExchange(p, (LONG)v); }
static void fs_inc(fs_atomic *p) { (void)InterlockedIncrement(p); }
static uint32_t fs_take(fs_atomic *p) { return (uint32_t)InterlockedExchange(p, 0); }
static uint32_t fs_site_load(const uint32_t *p) { return fs_load((const fs_atomic *)p); }
static void fs_site_store(uint32_t *p, uint32_t v) { fs_store((fs_atomic *)p, v); }
static LARGE_INTEGER fs_frequency;
static uint64_t fs_tick(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (uint64_t)(t.QuadPart / fs_frequency.QuadPart) * UINT64_C(1000000000) +
        (uint64_t)((double)(t.QuadPart % fs_frequency.QuadPart) * 1000000000.0 / (double)fs_frequency.QuadPart);
}
static void fs_sleep(void) { Sleep(4); }
static int fs_would_block(void) { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR; }
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>
#ifdef __APPLE__
#include <mach/mach_time.h>
#endif
#define FS_TLS __thread
typedef int fs_socket;
#define FS_BAD_SOCKET (-1)
#define fs_socket_close close
typedef pthread_t fs_worker;
typedef uint32_t fs_atomic;
static pthread_mutex_t fs_meta_lock = PTHREAD_MUTEX_INITIALIZER;
static void fs_lock(void) { (void)pthread_mutex_lock(&fs_meta_lock); }
static void fs_unlock(void) { (void)pthread_mutex_unlock(&fs_meta_lock); }
static uint32_t fs_load(const fs_atomic *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void fs_store(fs_atomic *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static void fs_inc(fs_atomic *p) { (void)__atomic_add_fetch(p, 1, __ATOMIC_RELAXED); }
static uint32_t fs_take(fs_atomic *p) { return __atomic_exchange_n(p, 0, __ATOMIC_ACQ_REL); }
static uint32_t fs_site_load(const uint32_t *p) { return fs_load(p); }
static void fs_site_store(uint32_t *p, uint32_t v) { fs_store(p, v); }
static uint64_t fs_tick(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) return 0;
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}
static void fs_sleep(void) { struct timespec t = {0, 4000000}; (void)nanosleep(&t, 0); }
static int fs_would_block(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR; }
#endif

#ifndef FS_RING_CAPACITY
#define FS_RING_CAPACITY 2048
#endif
#if FS_RING_CAPACITY < 2 || (FS_RING_CAPACITY & (FS_RING_CAPACITY - 1)) || FS_RING_CAPACITY > 1048576
#error FS_RING_CAPACITY must be a power of two between 2 and 1048576
#endif
#define FS_MAX_THREADS 64
#define FS_MAX_SITES 4096
#define FS_BATCH 128

typedef struct fs_event {
    uint64_t tick;
    uint32_t value;
    uint16_t site;
    unsigned char kind;
    uint32_t seq; /* internal only; the wire event remains 16 bytes */
} fs_event;
typedef struct fs_ring {
    fs_atomic write_at;
    fs_atomic read_at;
    fs_event events[FS_RING_CAPACITY];
} fs_ring;

static int fs_ring_push(fs_ring *r, uint64_t tick, uint32_t value, uint16_t site, unsigned char kind, uint32_t seq) {
    const uint32_t w = fs_load(&r->write_at);
    fs_event *e;
    if (w - fs_load(&r->read_at) >= FS_RING_CAPACITY) return 0;
    e = &r->events[w & (FS_RING_CAPACITY - 1)];
    e->tick = tick; e->value = value; e->site = site; e->kind = kind; e->seq = seq;
    fs_store(&r->write_at, w + 1);
    return 1;
}
static int fs_ring_pop(fs_ring *r, fs_event *e) {
    const uint32_t i = fs_load(&r->read_at);
    if (i == fs_load(&r->write_at)) return 0;
    *e = r->events[i & (FS_RING_CAPACITY - 1)];
    fs_store(&r->read_at, i + 1);
    return 1;
}

typedef struct fs_site_meta {
    const char *file;
    uint32_t line;
    char name[256];
} fs_site_meta;
typedef struct fs_thread_slot {
    fs_ring ring;
    fs_atomic committed_attempts;
    uint32_t next_attempt; /* producer only */
    fs_atomic name_version;
    char name[256];
} fs_thread_slot;
typedef struct fs_connection {
    fs_socket fd;
    uint32_t sites_sent;
    uint32_t thread_versions[FS_MAX_THREADS];
    unsigned char control[13];
    size_t control_used;
} fs_connection;
static fs_thread_slot fs_threads[FS_MAX_THREADS];
static fs_site_meta fs_sites[FS_MAX_SITES];
static unsigned fs_thread_count, fs_site_count;
static fs_atomic fs_running, fs_capture, fs_generation, fs_global_drops;
static fs_worker fs_collector;
static char fs_host[64], fs_session_name[256];
static unsigned short fs_port;
static uint64_t fs_origin;
static FS_TLS fs_thread_slot *fs_local;
static FS_TLS uint32_t fs_local_generation;
static FS_TLS int fs_local_unavailable;
typedef struct fs_scope_cache {
    const char *file;
    uint32_t line;
    uint16_t id;
} fs_scope_cache;
static FS_TLS fs_scope_cache fs_scope_cache_entries[32];

static size_t fs_copy(char *dst, const char *src, size_t limit) {
    size_t i = 0;
    if (src) {
        while (i < limit && src[i]) { dst[i] = src[i]; ++i; }
        if (i && i == limit) {
            size_t first = i - 1;
            unsigned char lead;
            unsigned width;
            while (first && ((unsigned char)dst[first] & 0xc0u) == 0x80u) --first;
            lead = (unsigned char)dst[first];
            width = lead < 0x80u ? 1u : lead < 0xe0u ? 2u : lead < 0xf0u ? 3u : 4u;
            if (i - first < width) i = first;
        }
    }
    dst[i] = 0;
    return i;
}
static fs_thread_slot *fs_get_thread(void) {
    const uint32_t generation = fs_load(&fs_generation);
    if (generation != fs_local_generation) {
        fs_local_generation = generation;
        fs_local = 0;
        fs_local_unavailable = 0;
    }
    if (!fs_local && !fs_local_unavailable) {
        fs_lock();
        if (fs_thread_count < FS_MAX_THREADS) {
            fs_local = &fs_threads[fs_thread_count++];
            fs_copy(fs_local->name, "Thread", 255);
            fs_store(&fs_local->name_version, 1);
        } else fs_local_unavailable = 1;
        fs_unlock();
    }
    return fs_local;
}
static uint16_t fs_register_site(const char *file, uint32_t line, const char *name, int find_existing) {
    unsigned i;
    if (find_existing) {
        for (i = 0; i < fs_site_count; ++i) {
            if (fs_sites[i].line == line && (fs_sites[i].file == file || strcmp(fs_sites[i].file, file) == 0))
                return (uint16_t)(i + 1);
        }
    }
    if (fs_site_count >= FS_MAX_SITES) return 0;
    i = fs_site_count++;
    fs_sites[i].file = file;
    fs_sites[i].line = line;
    fs_copy(fs_sites[i].name, name, 255);
    return (uint16_t)(i + 1);
}
static int fs_push_event(uint16_t id, unsigned char kind, uint32_t value) {
    fs_thread_slot *t = fs_get_thread();
    if (!t) { fs_inc(&fs_global_drops); return 0; }
    {
        const uint32_t seq = t->next_attempt++;
        const int accepted = fs_ring_push(&t->ring, fs_tick(), value, id, kind, seq);
        fs_store(&t->committed_attempts, seq + 1);
        return accepted;
    }
}
static int fs_emit_raw(fs_site *site, const char *name, unsigned char kind, uint32_t value) {
    uint32_t id = 0;
    if (!fs_load(&fs_running) || !fs_load(&fs_capture)) return 0;
    if (site) {
        id = fs_site_load(&site->id);
        if (!id) {
            fs_lock();
            id = fs_site_load(&site->id);
            if (!id) {
                id = fs_register_site(site->file, site->line, name, 0);
                fs_site_store(&site->id, id);
            }
            fs_unlock();
        }
        if (!id) { fs_inc(&fs_global_drops); return 0; }
    }
    return fs_push_event((uint16_t)id, kind, value);
}
int fs_emit(fs_site *site, const char *name, unsigned char kind, int32_t value) {
    return fs_emit_raw(site, name, kind, (uint32_t)value);
}
void fs_gpu_frame(fs_site *site, const char *name, uint64_t duration_ns) {
    if (site && duration_ns && duration_ns <= UINT32_MAX)
        (void)fs_emit_raw(site, name, 6, (uint32_t)duration_ns);
}
int fs_scope_begin(const char *file, uint32_t line, const char *name) {
    fs_scope_cache *c;
    if (!fs_load(&fs_running) || !fs_load(&fs_capture)) return 0;
    c = &fs_scope_cache_entries[line % 32];
    if (c->file != file || c->line != line || !c->id) {
        fs_lock();
        c->id = fs_register_site(file, line, name, 1);
        fs_unlock();
        c->file = file;
        c->line = line;
    }
    if (!c->id) { fs_inc(&fs_global_drops); return 0; }
    return fs_push_event(c->id, 1, 0);
}
void fs_set_thread_name(const char *name) {
    fs_thread_slot *t;
    if (!fs_load(&fs_running)) return;
    t = fs_get_thread();
    if (!t) { fs_inc(&fs_global_drops); return; }
    fs_lock();
    fs_copy(t->name, name, 255);
    fs_inc(&t->name_version);
    fs_unlock();
}
static void fs_u16(unsigned char *p, uint16_t v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
}
static void fs_u32(unsigned char *p, uint32_t v) {
    fs_u16(p, (uint16_t)v); fs_u16(p + 2, (uint16_t)(v >> 16));
}
static void fs_u64(unsigned char *p, uint64_t v) {
    fs_u32(p, (uint32_t)v); fs_u32(p + 4, (uint32_t)(v >> 32));
}
static int fs_sock_ready(fs_socket s, int writing, long usec) {
    fd_set f;
    struct timeval tv;
    tv.tv_sec = 0; tv.tv_usec = usec;
#ifndef _WIN32
    if (s < 0 || s >= FD_SETSIZE) return -1;
#endif
    FD_ZERO(&f); FD_SET(s, &f);
#ifdef _WIN32
    return select(0, writing ? 0 : &f, writing ? &f : 0, 0, &tv);
#else
    return select(s + 1, writing ? 0 : &f, writing ? &f : 0, 0, &tv);
#endif
}
static fs_socket fs_connect(void) {
    struct sockaddr_in address;
    fs_socket fd;
    int status;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(fs_port);
    if (inet_pton(AF_INET, fs_host, &address.sin_addr) != 1) return FS_BAD_SOCKET;
    fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == FS_BAD_SOCKET) return fd;
#ifdef _WIN32
    {
        u_long on = 1;
        if (ioctlsocket(fd, FIONBIO, &on) != 0) { fs_socket_close(fd); return FS_BAD_SOCKET; }
    }
#else
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0) { fs_socket_close(fd); return FS_BAD_SOCKET; }
#ifdef SO_NOSIGPIPE
    {
        int on = 1;
        if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on)) != 0) {
            fs_socket_close(fd); return FS_BAD_SOCKET;
        }
    }
#endif
#endif
    status = connect(fd, (struct sockaddr *)&address, sizeof(address));
    if (status != 0) {
        int error = 0;
#ifdef _WIN32
        int n = sizeof(error);
        char *ep = (char *)&error;
#else
        socklen_t n = sizeof(error);
        void *ep = &error;
#endif
        if (!fs_would_block() || fs_sock_ready(fd, 1, 100000) <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, ep, &n) != 0 || error != 0) {
            fs_socket_close(fd); return FS_BAD_SOCKET;
        }
    }
    return fd;
}
static int fs_write_all(fs_socket s, const unsigned char *data, size_t n) {
#ifdef MSG_NOSIGNAL
    const int flags = MSG_NOSIGNAL;
#else
    const int flags = 0;
#endif
    size_t written = 0;
    const uint64_t start = fs_tick();
    while (written < n) {
        const int rc = (int)send(s, (const char *)data + written, (int)(n - written), flags);
        if (rc <= 0) {
            if (rc == 0 || !fs_would_block() || fs_tick() - start > UINT64_C(100000000) ||
                fs_sock_ready(s, 1, 20000) < 0) return 0;
        } else written += (size_t)rc;
    }
    return 1;
}
static int fs_packet(fs_socket s, uint16_t kind, const unsigned char *payload, size_t n) {
    unsigned char h[12];
    memcpy(h, "FSCP", 4); fs_u16(h + 4, 1); fs_u16(h + 6, kind); fs_u32(h + 8, (uint32_t)n);
    return fs_write_all(s, h, sizeof(h)) && fs_write_all(s, payload, n);
}
static int fs_hello(fs_socket s) {
    unsigned char p[272];
    fs_u64(p, UINT64_C(1000000000)); fs_u64(p + 8, fs_origin);
    return fs_packet(s, 1, p, 16 + fs_copy((char *)p + 16, fs_session_name, 255));
}
static int fs_write_thread(fs_connection *c, unsigned idx) {
    unsigned char p[260];
    uint32_t ver = fs_load(&fs_threads[idx].name_version);
    size_t n;
    if (ver == c->thread_versions[idx]) return 1;
    fs_lock();
    ver = fs_load(&fs_threads[idx].name_version);
    n = fs_copy((char *)p + 4, fs_threads[idx].name, 255);
    fs_unlock();
    fs_u32(p, idx + 1);
    if (!fs_packet(c->fd, 2, p, n + 4)) return 0;
    c->thread_versions[idx] = ver;
    return 1;
}
static int fs_write_sites(fs_connection *c, unsigned through) {
    while (c->sites_sent < through) {
        unsigned char p[1289];
        const fs_site_meta *m = &fs_sites[c->sites_sent];
        const size_t n = fs_copy((char *)p + 8, m->name, 255);
        const size_t f = fs_copy((char *)p + 8 + n, m->file, 1024);
        fs_u16(p, (uint16_t)(c->sites_sent + 1)); fs_u32(p + 2, m->line);
        fs_u16(p + 6, (uint16_t)n);
        if (!fs_packet(c->fd, 3, p, 8 + n + f)) return 0;
        ++c->sites_sent;
    }
    return 1;
}
static int fs_drops(fs_socket s, unsigned id, uint64_t d) {
    unsigned char p[12];
    fs_u32(p, id); fs_u64(p + 4, d);
    return fs_packet(s, 5, p, sizeof(p));
}
static int fs_controls(fs_connection *c) {
    unsigned reads;
    for (reads = 0; reads != 8; ++reads) {
        const int n = (int)recv(c->fd, (char *)c->control + c->control_used,
                              (int)(sizeof(c->control) - c->control_used), 0);
        if (n < 0) return fs_would_block();
        if (!n) return 0;
        c->control_used += (size_t)n;
        if (c->control_used >= 12 &&
            memcmp(c->control, "FSCP\x01\x00\x06\x00\x01\x00\x00\x00", 12) != 0)
            return 0;
        if (c->control_used == sizeof(c->control)) {
            if (c->control[12] > 1) return 0;
            fs_store(&fs_capture, c->control[12]);
            c->control_used = 0;
        }
    }
    return 1;
}
static int fs_flush_events(fs_connection *c, uint64_t *pending, unsigned id,
                           unsigned char *packet, unsigned n, unsigned through) {
    if (!n) return 1;
    if (c->fd == FS_BAD_SOCKET) {
        *pending += n;
        return 1;
    }
    fs_u32(packet, id);
    if (!fs_write_sites(c, through) || !fs_packet(c->fd, 4, packet, 4 + n * 16)) {
        *pending += n;
        return 0;
    }
    return 1;
}
static int fs_flush_drops(fs_connection *c, uint64_t *pending, unsigned id) {
    if (c->fd == FS_BAD_SOCKET || !*pending) return 1;
    if (!fs_drops(c->fd, id, *pending)) return 0;
    *pending = 0;
    return 1;
}
static int fs_drain(fs_connection *c, uint64_t *pending, uint32_t *expected) {
    unsigned count, idx, sites;
    fs_lock(); count = fs_thread_count; sites = fs_site_count; fs_unlock();
    if (c->fd != FS_BAD_SOCKET && !fs_write_sites(c, sites)) return 0;
    pending[0] += fs_take(&fs_global_drops);
    if (!fs_flush_drops(c, &pending[0], 0)) return 0;
    for (idx = 0; idx < count; ++idx) {
        unsigned char packet[4 + FS_BATCH * 16];
        unsigned n = 0, through = 0, read_n;
        fs_event e;
        fs_thread_slot *t = &fs_threads[idx];
        uint64_t *drops = &pending[idx + 1];
        if (c->fd != FS_BAD_SOCKET && !fs_write_thread(c, idx)) return 0;
        if (!fs_flush_drops(c, drops, idx + 1)) return 0;
        for (read_n = 0; read_n < FS_BATCH && fs_ring_pop(&t->ring, &e); ++read_n) {
            unsigned char *p;
            if (e.seq != expected[idx]) {
                /* A gap comes after previous records and before later ones. */
                const int ok = fs_flush_events(c, drops, idx + 1, packet, n, through);
                *drops += (uint32_t)(e.seq - expected[idx]);
                expected[idx] = e.seq + 1;
                if (!ok || !fs_flush_drops(c, drops, idx + 1)) { ++*drops; return 0; }
                n = 0; through = 0;
            }
            expected[idx] = e.seq + 1;
            p = packet + 4 + n * 16;
            fs_u64(p, e.tick); fs_u32(p + 8, (uint32_t)e.value); fs_u16(p + 12, e.site);
            p[14] = e.kind; p[15] = 0;
            if (e.site > through) through = e.site;
            ++n;
        }
        if (!fs_flush_events(c, drops, idx + 1, packet, n, through)) return 0;
        /* Observe the producer's commit count BEFORE testing for empty.
         * Every accepted event counted in committed had already been published. */
        {
            const uint32_t committed = fs_load(&t->committed_attempts);
            const uint32_t gap = committed - expected[idx];
            if (gap && gap < UINT32_C(0x80000000) &&
                fs_load(&t->ring.read_at) == fs_load(&t->ring.write_at)) {
                *drops += gap;
                expected[idx] = committed;
                if (!fs_flush_drops(c, drops, idx + 1)) return 0;
            }
        }
    }
    return 1;
}
static void fs_disconnect(fs_connection *c) {
    if (c->fd != FS_BAD_SOCKET) fs_socket_close(c->fd);
    memset(c, 0, sizeof(*c)); c->fd = FS_BAD_SOCKET;
    fs_store(&fs_capture, 1);
}
#ifdef _WIN32
static DWORD WINAPI fs_collect(void *unused) {
#else
static void *fs_collect(void *unused) {
#endif
    fs_connection c;
    uint64_t pending[FS_MAX_THREADS + 1] = {0};
    uint32_t expected[FS_MAX_THREADS] = {0};
    uint64_t retry_at = 0;
    (void)unused;
    memset(&c, 0, sizeof(c)); c.fd = FS_BAD_SOCKET;
    while (fs_load(&fs_running)) {
        if (c.fd == FS_BAD_SOCKET && fs_tick() >= retry_at) {
            c.fd = fs_connect();
            if (c.fd != FS_BAD_SOCKET && !fs_hello(c.fd)) fs_disconnect(&c);
            retry_at = fs_tick() + UINT64_C(250000000);
        }
        if (c.fd != FS_BAD_SOCKET && !fs_controls(&c)) fs_disconnect(&c);
        if (!fs_drain(&c, pending, expected)) fs_disconnect(&c);
        fs_sleep();
    }
    if (c.fd != FS_BAD_SOCKET) {
        unsigned i;
        /* Bound shutdown latency while giving the collector a final chance. */
        for (i = 0; i < (FS_RING_CAPACITY + FS_BATCH - 1) / FS_BATCH && i < 16; ++i)
            if (!fs_drain(&c, pending, expected)) break;
    }
    fs_disconnect(&c);
    return 0;
}
int fs_start(const char *host, unsigned short port, const char *session_name) {
    struct in_addr address;
    unsigned i;
#ifdef _WIN32
    WSADATA winsock;
#endif
    if (fs_load(&fs_running) || !port) return 0;
    if (!host || strcmp(host, "localhost") == 0) host = "127.0.0.1";
#ifdef _WIN32
    if (!QueryPerformanceFrequency(&fs_frequency) || WSAStartup(MAKEWORD(2, 2), &winsock) != 0) return 0;
#endif
    if (inet_pton(AF_INET, host, &address) != 1) {
#ifdef _WIN32
        WSACleanup();
#endif
        return 0;
    }
    fs_copy(fs_host, host, sizeof(fs_host) - 1);
    fs_copy(fs_session_name, session_name ? session_name : "FrameScope", 255);
    fs_port = port;
    fs_origin = fs_tick();
    fs_thread_count = 0;
    for (i = 0; i < FS_MAX_THREADS; ++i) {
        fs_store(&fs_threads[i].ring.write_at, 0); fs_store(&fs_threads[i].ring.read_at, 0);
        fs_store(&fs_threads[i].committed_attempts, 0); fs_threads[i].next_attempt = 0;
        fs_store(&fs_threads[i].name_version, 0);
    }
    fs_store(&fs_global_drops, 0);
    fs_inc(&fs_generation); fs_store(&fs_capture, 1); fs_store(&fs_running, 1);
#ifdef _WIN32
    fs_collector = CreateThread(0, 0, fs_collect, 0, 0, 0);
    if (!fs_collector) { fs_store(&fs_running, 0); WSACleanup(); return 0; }
#else
    if (pthread_create(&fs_collector, 0, fs_collect, 0) != 0) { fs_store(&fs_running, 0); return 0; }
#endif
    return 1;
}
void fs_stop(void) {
    if (!fs_load(&fs_running)) return;
    fs_store(&fs_running, 0);
#ifdef _WIN32
    (void)WaitForSingleObject(fs_collector, INFINITE);
    CloseHandle(fs_collector);
    WSACleanup();
#else
    (void)pthread_join(fs_collector, 0);
#endif
}
#endif
