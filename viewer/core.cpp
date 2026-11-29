// SPDX-License-Identifier: Apache-2.0
#include "core.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <limits>
#include <utility>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <arpa/inet.h>
#  include <cerrno>
#  include <fcntl.h>
#  include <netinet/tcp.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif

namespace fs {
namespace {

constexpr std::size_t max_payload = 65536;
constexpr std::size_t max_threads = 256;
constexpr std::size_t max_sites = 16384;
constexpr std::size_t max_depth = 256;
constexpr std::size_t keep_zones = 8192;
constexpr std::size_t keep_points = 4096;

std::uint16_t le16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (std::uint16_t(p[1]) << 8));
}
std::uint32_t le32(const std::uint8_t* p) {
    return std::uint32_t(le16(p)) | (std::uint32_t(le16(p + 2)) << 16);
}
std::uint64_t le64(const std::uint8_t* p) {
    return std::uint64_t(le32(p)) | (std::uint64_t(le32(p + 4)) << 32);
}
std::int32_t signed32(std::uint32_t n) {
    if (n <= std::uint32_t(std::numeric_limits<std::int32_t>::max())) return static_cast<std::int32_t>(n);
    return -1 - static_cast<std::int32_t>(~n);
}
std::string text(const std::uint8_t* p, std::size_t count) {
    return std::string(reinterpret_cast<const char*>(p), count);
}

template<class T>
void append(std::deque<T>& q, T v, std::size_t limit) {
    if (q.size() == limit) q.pop_front();
    q.push_back(v);
}

#ifdef _WIN32
using Socket = SOCKET;
using Socklen = int;
constexpr Socket invalid_socket = INVALID_SOCKET;
int socket_error() { return WSAGetLastError(); }
bool retryable(int e) { return e == WSAEWOULDBLOCK || e == WSAEINTR; }
void close_socket(Socket fd) { if (fd != invalid_socket) closesocket(fd); }
bool nonblocking(Socket fd) {
    u_long on = 1;
    return ioctlsocket(fd, FIONBIO, &on) == 0;
}
constexpr int send_flags = 0;
#else
using Socket = int;
using Socklen = socklen_t;
constexpr Socket invalid_socket = -1;
int socket_error() { return errno; }
bool retryable(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == EINTR; }
void close_socket(Socket fd) { if (fd != invalid_socket) close(fd); }
bool nonblocking(Socket fd) {
    const int flags = fcntl(fd, F_GETFL);
    return flags != -1 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}
# ifdef MSG_NOSIGNAL
constexpr int send_flags = MSG_NOSIGNAL;
# else
constexpr int send_flags = 0;
# endif
#endif

bool configure_peer(Socket fd) {
#ifdef SO_NOSIGPIPE
    int on = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, reinterpret_cast<const char*>(&on), sizeof(on)) != 0)
        return false;
#endif
    return nonblocking(fd);
}

} // namespace

bool Decoder::fail(const char* message) {
    error_ = message;
    ready_ = false;
    return false;
}

void Decoder::reset() {
    ready_ = false;
    header_used_ = payload_used_ = 0;
    payload_.clear();
    error_.clear();
    close_zones();
}

void Decoder::set_recording(bool enabled) {
    if (recording_ == enabled) return;
    recording_ = enabled;
    close_zones();
}

void Decoder::close_zones() {
    for (auto& entry : session_.threads) {
        entry.second.open_.clear();
        entry.second.excess_depth_ = 0;
    }
}

bool Decoder::feed(const std::uint8_t* data, std::size_t count) {
    if (!error_.empty()) return false;
    if (!data && count) return fail("Missing stream bytes");
    while (count) {
        if (header_used_ < header_.size()) {
            const auto n = std::min(count, header_.size() - header_used_);
            std::memcpy(header_.data() + header_used_, data, n);
            header_used_ += n;
            data += n;
            count -= n;
            if (header_used_ != header_.size()) continue;
            if (std::memcmp(header_.data(), "FSCP", 4) != 0) return fail("Invalid protocol magic");
            if (le16(header_.data() + 4) != 1) return fail("Unsupported protocol version");
            type_ = le16(header_.data() + 6);
            const auto length = le32(header_.data() + 8);
            if (length > max_payload) return fail("Packet exceeds 64 KiB limit");
            if (type_ < 1 || type_ > 5) return fail("Invalid producer packet type");
            if (!ready_ && type_ != 1) return fail("Expected HELLO before data");
            if (ready_ && type_ == 1) return fail("Unexpected second HELLO");
            payload_.resize(length);
            payload_used_ = 0;
        }
        const auto n = std::min(count, payload_.size() - payload_used_);
        if (n) {
            std::memcpy(payload_.data() + payload_used_, data, n);
            payload_used_ += n;
            data += n;
            count -= n;
        }
        if (payload_used_ == payload_.size()) {
            if (!accept_packet()) return false;
            header_used_ = 0;
        }
    }
    return true;
}

bool Decoder::accept_packet() {
    const auto* p = payload_.data();
    const auto n = payload_.size();
    switch (type_) {
    case 1: {
        if (n < 16 || n > 16 + 255) return fail("Invalid HELLO length");
        const auto hz = le64(p);
        if (hz == 0) return fail("Invalid clock frequency");
        const auto serial = session_.serial + 1;
        session_ = {};
        session_.serial = serial;
        session_.tick_hz = hz;
        session_.origin = session_.latest = le64(p + 8);
        session_.name = text(p + 16, n - 16);
        ready_ = true;
        return true;
    }
    case 2: {
        if (n < 4 || n > 4 + 255 || le32(p) == 0) return fail("Invalid THREAD metadata");
        const auto id = le32(p);
        auto it = session_.threads.find(id);
        if (it == session_.threads.end()) {
            if (session_.threads.size() >= max_threads) return fail("Too many registered threads");
            it = session_.threads.try_emplace(id).first;
        }
        it->second.name = text(p + 4, n - 4);
        return true;
    }
    case 3: {
        if (n < 8 || le16(p) == 0) return fail("Invalid SITE metadata");
        const std::size_t name_length = le16(p + 6);
        if (name_length > 255 || name_length > n - 8 || n - 8 - name_length > 1024)
            return fail("Invalid SITE string lengths");
        const auto id = le16(p);
        Site site{text(p + 8, name_length), text(p + 8 + name_length, n - 8 - name_length), le32(p + 2)};
        const auto old = session_.sites.find(id);
        if (old != session_.sites.end()) {
            if (old->second.line != site.line || old->second.name != site.name || old->second.file != site.file)
                return fail("Conflicting SITE registration");
            return true;
        }
        if (session_.sites.size() >= max_sites) return fail("Too many registered sites");
        session_.sites.emplace(id, std::move(site));
        return true;
    }
    case 4: {
        if (n < 20 || (n - 4) % 16 != 0) return fail("Invalid EVENTS length");
        auto it = session_.threads.find(le32(p));
        if (it == session_.threads.end()) return fail("EVENTS references an unknown thread");
        // Validate the complete batch before publishing any updates.
        for (std::size_t i = 4; i < n; i += 16) {
            const auto* event = p + i;
            const auto site = le16(event + 12);
            const unsigned kind = event[14];
            if (kind < 1 || kind > 6 || event[15] != 0) return fail("Invalid event kind or reserved bits");
            if (!site && kind != 2 && kind != 3) return fail("Missing event site");
            if (kind == 6 && !le32(event + 8)) return fail("Invalid GPU frame duration");
            if (site && session_.sites.find(site) == session_.sites.end())
                return fail("Event references an unknown site");
        }
        if (!recording_) return true;
        auto& thread = it->second;
        for (std::size_t i = 4; i < n; i += 16) {
            const auto* event = p + i;
            const auto tick = le64(event);
            const auto site = le16(event + 12);
            const unsigned kind = event[14];
            session_.latest = std::max(session_.latest, tick);
            switch (kind) {
            case 1:
                if (thread.open_.size() < max_depth)
                    thread.open_.push_back({tick, tick, site, static_cast<unsigned>(thread.open_.size())});
                else if (thread.excess_depth_ < std::numeric_limits<std::size_t>::max())
                    ++thread.excess_depth_;
                break;
            case 2:
                if (thread.excess_depth_) --thread.excess_depth_;
                else if (!thread.open_.empty()) {
                    Zone zone = thread.open_.back();
                    thread.open_.pop_back();
                    if (tick >= zone.begin && (!site || site == zone.site)) {
                        zone.end = tick;
                        append(thread.zones, zone, keep_zones);
                    }
                }
                break;
            case 3: append(thread.frames, tick, keep_points); break;
            case 4: append(thread.counters, Point{tick, site, signed32(le32(event + 8))}, keep_points); break;
            case 5: append(thread.markers, Point{tick, site, signed32(le32(event + 8))}, keep_points); break;
            case 6: append(thread.gpu_frames, GpuFrame{tick, site, le32(event + 8)}, keep_points); break;
            default: break; // already validated
            }
        }
        return true;
    }
    case 5: {
        if (n != 12) return fail("Invalid DROPS length");
        const auto thread_id = le32(p);
        const auto delta = le64(p + 4);
        if (thread_id == 0) {
            session_.dropped += std::min(delta, std::numeric_limits<std::uint64_t>::max() - session_.dropped);
            return true;
        }
        auto it = session_.threads.find(thread_id);
        if (it == session_.threads.end()) return fail("DROPS references an unknown thread");
        auto& thread = it->second;
        if (delta) {
            thread.dropped += std::min(delta, std::numeric_limits<std::uint64_t>::max() - thread.dropped);
            thread.open_.clear();
            thread.excess_depth_ = 0;
        }
        return true;
    }
    default: return fail("Invalid packet type");
    }
}

struct Server::Impl {
    using Clock = std::chrono::steady_clock;
    Socket listener = invalid_socket, peer = invalid_socket;
    std::uint16_t local_port = 0;
    Decoder decoder;
    bool want_capture = true, last_capture = true;
    bool socket_ready = true;
    std::string error;
    // Preserve a partially sent packet while coalescing unsent user toggles.
    std::array<std::uint8_t, 13> control{{'F','S','C','P',1,0,6,0,1,0,0,0,0}};
    std::size_t control_used = 0;
    bool control_pending = false;
    Clock::time_point deadline{};

    Impl() {
#ifdef _WIN32
        WSADATA data{};
        socket_ready = WSAStartup(MAKEWORD(2, 2), &data) == 0;
#endif
    }
    ~Impl() {
        close_socket(peer);
        close_socket(listener);
#ifdef _WIN32
        if (socket_ready) WSACleanup();
#endif
    }
    void disconnect() {
        close_socket(peer);
        peer = invalid_socket;
        decoder.reset();
        last_capture = true; // producer defaults to ON on new connection
        control_used = 0;
        control_pending = false;
    }
    void report(const char* operation, int code) {
        error = std::string(operation) + " (socket error " + std::to_string(code) + ")";
    }
    void flush_control() {
        if (!decoder.ready() || peer == invalid_socket) return;
        // Complete at most one old write plus one update during a poll.
        for (unsigned i = 0; i < 2; ++i) {
            if (!control_pending || !control_used) {
                if (want_capture == last_capture) {
                    control_pending = false;
                    return;
                }
                control.back() = want_capture ? 1 : 0;
                control_pending = true;
            }
            const auto sent = send(peer, reinterpret_cast<const char*>(control.data() + control_used),
                                   static_cast<int>(control.size() - control_used), send_flags);
            if (sent <= 0) {
                const int e = sent < 0 ? socket_error() : 0;
                if (sent < 0 && retryable(e)) return;
                report("Capture command failed", e);
                disconnect();
                return;
            }
            control_used += static_cast<std::size_t>(sent);
            if (control_used != control.size()) return;
            last_capture = control.back() != 0;
            control_used = 0;
            control_pending = false;
        }
    }
};

Server::Server() : impl_(std::make_unique<Impl>()) {}
Server::~Server() = default;

bool Server::listen(std::uint16_t port) {
    stop();
    auto& a = *impl_;
    if (!a.socket_ready) {
        a.error = "Could not initialize WinSock";
        return false;
    }
    const auto fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == invalid_socket) {
        a.report("Could not create listener", socket_error());
        return false;
    }
#ifdef _WIN32
    const int on = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof(on)) != 0) {
        a.report("Could not secure listener address", socket_error());
        close_socket(fd);
        return false;
    }
#else
    const int on = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) != 0) {
        a.report("Could not set listener options", socket_error());
        close_socket(fd);
        return false;
    }
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    Socklen size = sizeof(addr);
    if (!nonblocking(fd) || bind(fd, reinterpret_cast<const sockaddr*>(&addr), size) != 0 ||
        ::listen(fd, 4) != 0 || getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &size) != 0) {
        a.report("Could not listen on loopback", socket_error());
        close_socket(fd);
        return false;
    }
    a.listener = fd;
    a.local_port = ntohs(addr.sin_port);
    return true;
}

void Server::stop() {
    auto& a = *impl_;
    a.disconnect();
    close_socket(a.listener);
    a.listener = invalid_socket;
    a.local_port = 0;
    a.error.clear();
}

void Server::poll() {
    auto& a = *impl_;
    if (a.listener == invalid_socket) return;
    if (a.peer == invalid_socket) {
        const auto fd = accept(a.listener, nullptr, nullptr);
        if (fd == invalid_socket) {
            const int e = socket_error();
            if (!retryable(e)) a.report("Accept failed", e);
            return;
        }
        if (!configure_peer(fd)) {
            a.report("Could not configure producer socket", socket_error());
            close_socket(fd);
            return;
        }
        a.error.clear();
        a.peer = fd;
        a.deadline = Impl::Clock::now() + std::chrono::seconds(5);
    }
    a.flush_control();
    if (a.peer == invalid_socket) return;
    std::array<std::uint8_t, 8192> buffer{};
    // At most 128 KiB per GUI frame; TCP backpressure goes to the collector, not application threads.
    for (unsigned i = 0; i < 16; ++i) {
        const auto n = recv(a.peer, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0);
        if (n == 0) {
            a.disconnect();
            return;
        }
        if (n < 0) {
            const int e = socket_error();
            if (retryable(e)) break;
            a.report("Producer connection ended", e);
            a.disconnect();
            return;
        }
        if (!a.decoder.feed(buffer.data(), static_cast<std::size_t>(n))) {
            a.error = a.decoder.error();
            a.disconnect();
            return;
        }
    }
    if (!a.decoder.ready() && Impl::Clock::now() >= a.deadline) {
        a.error = "Producer did not submit HELLO in time";
        a.disconnect();
        return;
    }
    a.flush_control();
}

bool Server::set_capture(bool enabled) {
    impl_->want_capture = enabled;
    impl_->decoder.set_recording(enabled);
    if (connected()) impl_->flush_control();
    return connected();
}
bool Server::connected() const { return impl_->decoder.ready(); }
bool Server::listening() const { return impl_->listener != invalid_socket; }
std::uint16_t Server::port() const { return impl_->local_port; }
bool Server::capturing() const { return impl_->want_capture; }
const std::string& Server::error() const { return impl_->error; }
const Session& Server::session() const { return impl_->decoder.session(); }

} // namespace fs
