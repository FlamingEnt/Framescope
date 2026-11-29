// SPDX-License-Identifier: Apache-2.0
#include "core.hpp"
#include "framescope.h"
#include <chrono>
#include <cstdio>
#include <thread>
#include <functional>

static bool wait_for(fs::Server& server, const std::function<bool()>& condition) {
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    do {
        server.poll();
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } while (std::chrono::steady_clock::now() < until);
    return false;
}
static bool report(bool ok, const char* description) {
    if (!ok) std::fprintf(stderr, "Failed: %s\n", description);
    return ok;
}
static void emit() {
    FS_THREAD("Integration");
    FS_FRAME();
    FS_BEGIN("outer");
    FS_BEGIN("inner");
    FS_COUNTER("objects", 37);
    FS_GPU_FRAME("Test GPU", 16500000);
    FS_GPU_FRAME("Large GPU duration", 4000000000ULL);
    FS_GPU_FRAME("Overflow", 4294967296ULL);
    FS_GPU_FRAME("Zero", 0);
    FS_MARKER("present");
    FS_END();
    FS_END();
    FS_FRAME();
}
static bool captured(const fs::Session& session) {
    bool inner = false, outer = false, counter = false, marker = false, gpu = false;
    for (const auto& id_thread : session.threads) {
        const auto& t = id_thread.second;
        if (t.name != "Integration" || t.frames.size() < 2) continue;
        for (const auto& z : t.zones) {
            const auto it = session.sites.find(z.site);
            if (it == session.sites.end() || z.end < z.begin) continue;
            if (it->second.name == "inner" && z.depth == 1) inner = true;
            if (it->second.name == "outer" && z.depth == 0) outer = true;
        }
        for (const auto& c : t.counters) if (c.value == 37) counter = true;
        marker = !t.markers.empty();
        gpu = t.gpu_frames.size() == 2 &&
            session.sites.at(t.gpu_frames[0].site).name == "Test GPU" &&
            t.gpu_frames[0].duration_ns == 16500000u &&
            t.gpu_frames[0].tick >= t.frames.front() &&
            t.gpu_frames[0].tick <= t.frames.back() &&
            t.gpu_frames[1].duration_ns == 4000000000u;
    }
    return session.name == "SDK integration" && session.tick_hz == 1000000000ULL &&
           inner && outer && counter && marker && gpu;
}
int main() {
    fs::Server server;
    if (!report(server.listen(0) && server.port(), "ephemeral listener")) return 1;
    const auto port = server.port();
    if (!report(fs_start("127.0.0.1", port, "SDK integration") == 1, "SDK start")) return 1;
    bool ok = report(wait_for(server, [&] { return server.connected(); }), "first handshake");
    if (ok) {
        emit();
        ok = report(wait_for(server, [&] { return captured(server.session()); }), "event stream");
    }
    if (ok) {
        server.stop();
        ok = report(server.listen(port), "restart listener") &&
             report(wait_for(server, [&] { return server.connected(); }), "reconnected handshake");
        if (ok) {
            emit();
            ok = report(wait_for(server, [&] { return captured(server.session()); }), "metadata replay and events after reconnect");
        }
    }
    fs_stop();
    return ok ? 0 : 1;
}
