// SPDX-License-Identifier: Apache-2.0
#if defined(_WIN32) && !defined(NOMINMAX)
#  define NOMINMAX
#endif
#include "core.hpp"
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <thread>
#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
using Sock = SOCKET;
static constexpr Sock bad = INVALID_SOCKET;
#else
#  include <arpa/inet.h>
#  include <sys/socket.h>
#  include <sys/time.h>
#  include <unistd.h>
using Sock = int;
static constexpr Sock bad = -1;
#endif
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << '\n'; std::exit(1); } } while (false)
using Bytes = std::vector<std::uint8_t>;
static void le(Bytes& v, std::uint64_t n, unsigned len) {
    while (len--) { v.push_back(static_cast<std::uint8_t>(n)); n >>= 8; }
}
static Bytes packet(unsigned type, const Bytes& b) {
    Bytes v{'F','S','C','P'};
    le(v, 1, 2); le(v, type, 2); le(v, b.size(), 4);
    v.insert(v.end(), b.begin(), b.end());
    return v;
}
static Bytes hello() {
    Bytes b;
    le(b, 1'000'000'000, 8); le(b, 100, 8);
    b.insert(b.end(), {'d','e','m','o'});
    return packet(1, b);
}
static Bytes thread() {
    return packet(2, {1,0,0,0,'M','a','i','n'});
}
static Bytes site() {
    return packet(3, {1,0,42,0,0,0,4,0,'W','o','r','k','a','.','c'});
}
static void record(Bytes& b, std::uint64_t t, std::uint16_t s, unsigned k, std::uint32_t n = 0) {
    le(b, t, 8); le(b, n, 4); le(b, s, 2); le(b, k, 1); le(b, 0, 1);
}
static Bytes events() {
    Bytes b{1,0,0,0};
    record(b, 101, 1, 1); record(b, 102, 1, 1); record(b, 104, 0, 2);
    record(b, 106, 0, 2); record(b, 107, 0, 3);
    record(b, 108, 1, 4, 0xfffffffa); record(b, 109, 1, 5);
    return packet(4, b);
}
static void test_parser() {
    fs::Decoder d;
    const auto h = hello();
    for (std::uint8_t c : h) CHECK(d.feed(&c, 1));
    CHECK(d.ready()); CHECK(d.session().origin == 100); CHECK(d.session().name == "demo");
    auto b = thread();
    auto s = site(); auto e = events();
    b.insert(b.end(), s.begin(), s.end()); b.insert(b.end(), e.begin(), e.end());
    CHECK(d.feed(b.data(), b.size()));
    CHECK(d.session().sites.at(1).line == 42);
    const auto& t = d.session().threads.at(1);
    CHECK(t.name == "Main");
    CHECK(t.zones.size() == 2);
    CHECK(t.zones[0].depth == 1 && t.zones[0].begin == 102 && t.zones[0].end == 104);
    CHECK(t.zones[1].depth == 0 && t.zones[1].begin == 101 && t.zones[1].end == 106);
    CHECK(t.frames.size() == 1 && t.frames[0] == 107);
    CHECK(t.counters.size() == 1 && t.counters[0].value == -6);
    CHECK(t.markers.size() == 1 && t.markers[0].tick == 109);
    CHECK(d.session().latest == 109);
    Bytes open_zone{1,0,0,0}; record(open_zone, 110, 1, 1);
    auto before_pause = packet(4, open_zone);
    CHECK(d.feed(before_pause.data(), before_pause.size()));
    d.set_recording(false);
    CHECK(d.feed(e.data(), e.size()));
    CHECK(d.session().latest == 110); CHECK(t.zones.size() == 2);
    d.set_recording(true);
    Bytes end_zone{1,0,0,0}; record(end_zone, 120, 0, 2);
    auto after_pause = packet(4, end_zone);
    CHECK(d.feed(after_pause.data(), after_pause.size()));
    CHECK(t.zones.size() == 2); // Don't stitch a zone across the capture boundary.
    CHECK(d.feed(before_pause.data(), before_pause.size()));
    auto drops = packet(5, {1,0,0,0,7,0,0,0,0,0,0,0});
    CHECK(d.feed(drops.data(), drops.size()));
    CHECK(t.dropped == 7);
    CHECK(d.feed(after_pause.data(), after_pause.size()));
    CHECK(t.zones.size() == 2); // A known gap must not fabricate a complete zone.
    const auto renamed = packet(2, {1,0,0,0,'R','e','n','a','m','e','d'});
    CHECK(d.feed(renamed.data(), renamed.size()));
    CHECK(t.name == "Renamed" && t.zones.size() == 2 && t.dropped == 7);
    auto unregistered = packet(5, {0,0,0,0,9,0,0,0,0,0,0,0});
    CHECK(d.feed(unregistered.data(), unregistered.size()));
    CHECK(d.session().dropped == 9 && t.dropped == 7);
    auto saturated = packet(5, {0,0,0,0,255,255,255,255,255,255,255,255});
    CHECK(d.feed(saturated.data(), saturated.size()));
    CHECK(d.session().dropped == std::numeric_limits<std::uint64_t>::max());
    Bytes bad_gpu{1,0,0,0};
    record(bad_gpu, 130, 1, 6, 16'000'000);
    record(bad_gpu, 131, 1, 6, 0); // The whole malformed batch must be rejected.
    auto gpu_batch = packet(4, bad_gpu);
    CHECK(!d.feed(gpu_batch.data(), gpu_batch.size()));
    CHECK(t.gpu_frames.empty());
    d.reset();
    CHECK(d.feed(h.data(), h.size()));
    CHECK(d.feed(b.data(), b.size()));
    auto malformed = packet(4, {1,0,0,0,17});
    CHECK(!d.feed(malformed.data(), malformed.size()));
    d.reset();
    auto early = thread();
    CHECK(!d.feed(early.data(), early.size()));
    d.reset();
    auto huge = h;
    huge[8] = 1; huge[9] = 0; huge[10] = 1; // >64 KiB payload
    CHECK(!d.feed(huge.data(), 12));
    d.reset(); auto wrong = h; wrong[4] = 2;
    CHECK(!d.feed(wrong.data(), wrong.size()));
    d.reset(); wrong = h; wrong[0] = 'X';
    CHECK(!d.feed(wrong.data(), wrong.size()));
    d.reset();
    CHECK(d.feed(h.data(), h.size())); CHECK(!d.feed(h.data(), h.size()));
    d.reset();
    CHECK(d.feed(h.data(), h.size()));
    early = packet(2, {0,0,0,0,'a'});
    CHECK(!d.feed(early.data(), early.size()));
    d.reset();
    CHECK(d.feed(h.data(), h.size()));
    early = packet(3, {1,0,42,0,0,0,50,0,'a'});
    CHECK(!d.feed(early.data(), early.size()));
    d.reset();
    CHECK(d.feed(h.data(), h.size()));
    early = thread(); CHECK(d.feed(early.data(), early.size()));
    s = site(); CHECK(d.feed(s.data(), s.size()));
    Bytes wrong_tail{1,0,0,0}; record(wrong_tail, 110, 1, 3); record(wrong_tail, 111, 200, 1);
    auto batch = packet(4, wrong_tail);
    CHECK(!d.feed(batch.data(), batch.size())); CHECK(d.session().threads.at(1).frames.empty());
}
static Sock client(std::uint16_t port) {
    Sock fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fd != bad);
    sockaddr_in addr{};
    addr.sin_family = AF_INET; addr.sin_port = htons(port); addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
#ifdef _WIN32
    DWORD ms = 1000;
    CHECK(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms)) == 0);
#else
    timeval tv{1, 0};
    CHECK(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0);
#endif
    return fd;
}
static void close_client(Sock fd) {
#ifdef _WIN32
    closesocket(fd);
#else
    close(fd);
#endif
}
static void transmit(Sock fd, const Bytes& bytes) {
    std::size_t off = 0;
    while (off < bytes.size()) {
        const auto n = send(fd, reinterpret_cast<const char*>(bytes.data() + off), static_cast<int>(bytes.size() - off), 0);
        CHECK(n > 0);
        off += static_cast<std::size_t>(n);
    }
}
template<class Ready>
static void spin(fs::Server& srv, Ready ready) {
    for (unsigned i = 0; i < 300 && !ready(); ++i) {
        srv.poll(); std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(ready());
}
static void capture_packet(Sock fd, std::uint8_t value) {
    const auto wanted = packet(6, {value});
    Bytes actual(wanted.size());
    std::size_t off = 0;
    while (off < actual.size()) {
        const auto n = recv(fd, reinterpret_cast<char*>(actual.data() + off), static_cast<int>(actual.size() - off), 0);
        CHECK(n > 0);
        off += static_cast<std::size_t>(n);
    }
    CHECK(actual == wanted);
}
static void test_socket() {
    fs::Server srv;
    CHECK(srv.listen(0)); CHECK(srv.listening()); CHECK(srv.port() != 0);
    Sock fd = client(srv.port());
    transmit(fd, hello()); transmit(fd, thread()); transmit(fd, site()); transmit(fd, events());
    spin(srv, [&]{ return srv.connected() && srv.session().latest == 109; });
    CHECK(srv.set_capture(false)); srv.poll(); capture_packet(fd, 0);
    CHECK(srv.set_capture(true)); srv.poll(); capture_packet(fd, 1);
    CHECK(srv.set_capture(false)); srv.poll(); capture_packet(fd, 0);
    close_client(fd);
    spin(srv, [&]{ return !srv.connected(); });
    CHECK(srv.session().latest == 109); CHECK(srv.listening());
    fd = client(srv.port());
    transmit(fd, hello());
    spin(srv, [&]{ return srv.connected(); });
    capture_packet(fd, 0); // paused across reconnect
    CHECK(srv.session().threads.empty());
    auto malformed = packet(99, {});
    transmit(fd, malformed);
    spin(srv, [&]{ return !srv.connected(); });
    CHECK(srv.listening()); CHECK(!srv.error().empty());
    close_client(fd);
    srv.stop();
    CHECK(!srv.connected()); CHECK(!srv.listening());
}
int main() {
    test_parser(); test_socket();
}
