// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fs {

struct Site {
    std::string name, file;
    std::uint32_t line = 0;
};

struct Zone {
    std::uint64_t begin = 0, end = 0;
    std::uint16_t site = 0;
    unsigned depth = 0;
};

struct Point {
    std::uint64_t tick = 0;
    std::uint16_t site = 0;
    std::int32_t value = 0;
};

struct GpuFrame {
    std::uint64_t tick = 0; // CPU time at result observation
    std::uint16_t site = 0;
    std::uint32_t duration_ns = 0;
};

struct Thread {
    std::string name;
    std::uint64_t dropped = 0;
    std::deque<Zone> zones;
    std::deque<std::uint64_t> frames;
    std::deque<Point> counters, markers;
    std::deque<GpuFrame> gpu_frames;

private:
    friend class Decoder;
    std::vector<Zone> open_;
    std::size_t excess_depth_ = 0;
};

struct Session {
    std::string name;
    std::uint64_t tick_hz = 0, origin = 0, latest = 0, serial = 0, dropped = 0;
    std::map<std::uint32_t, Thread> threads;
    std::map<std::uint16_t, Site> sites;
};

// Feed arbitrary TCP chunks. After failure, no further bytes are consumed until reset().
class Decoder {
public:
    bool feed(const std::uint8_t* data, std::size_t count);
    void reset(); // reset stream framing; preserve last completed session until a new HELLO
    void set_recording(bool enabled);
    bool ready() const { return ready_; }
    const Session& session() const { return session_; }
    const std::string& error() const { return error_; }

private:
    bool accept_packet();
    void close_zones();
    bool fail(const char* message);
    Session session_;
    std::array<std::uint8_t, 12> header_{};
    std::size_t header_used_ = 0, payload_used_ = 0;
    std::vector<std::uint8_t> payload_;
    std::uint16_t type_ = 0;
    bool ready_ = false, recording_ = true;
    std::string error_;
};

// One TCP producer, IPv4 loopback-only. poll() never blocks and bounds work per call.
// Use port 0 to ask the OS to choose an available port.
class Server {
public:
    Server();
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    bool listen(std::uint16_t port);
    void stop();
    void poll();
    bool set_capture(bool enabled);
    bool connected() const;
    bool listening() const;
    std::uint16_t port() const;
    bool capturing() const;
    const std::string& error() const;
    const Session& session() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fs
