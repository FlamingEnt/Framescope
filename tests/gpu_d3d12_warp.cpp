// SPDX-License-Identifier: Apache-2.0
#include "core.hpp"
#include "framescope_gpu_d3d12.h"

#include <dxgi1_4.h>
#include <wrl/client.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

using Microsoft::WRL::ComPtr;
using framescope::D3D12FrameTimer;

namespace {
constexpr UINT64 work_bytes = 16 * 1024 * 1024;
constexpr char thread_name[] = "D3D12 WARP";
constexpr char before_gpu[] = "WARP gate still closed";
constexpr char after_gpu[] = "WARP result polled";

bool check(bool ok, const char* stage) {
    if (!ok) std::fprintf(stderr, "D3D12 WARP: %s\n", stage);
    return ok;
}

bool check_hr(HRESULT hr, const char* stage) {
    if (FAILED(hr))
        std::fprintf(stderr, "D3D12 WARP: %s failed (HRESULT 0x%08lx)\n",
                     stage, static_cast<unsigned long>(hr));
    return SUCCEEDED(hr);
}

template<class Predicate>
bool wait_for(Predicate ready) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    do {
        if (ready()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

bool has_marker(const fs::Session& session, const char* name) {
    for (const auto& entry : session.threads) {
        const auto& thread = entry.second;
        if (thread.name != thread_name) continue;
        for (const auto& marker : thread.markers) {
            const auto site = session.sites.find(marker.site);
            if (site != session.sites.end() && site->second.name == name) return true;
        }
    }
    return false;
}

bool wait_for_marker(fs::Server& server, const char* name) {
    return wait_for([&] {
        server.poll();
        return has_marker(server.session(), name);
    });
}

bool check_samples(const fs::Session& session, std::size_t expected) {
    std::size_t count = 0;
    for (const auto& entry : session.threads) {
        const auto& thread = entry.second;
        for (const auto& frame : thread.gpu_frames) {
            ++count;
            const auto site = session.sites.find(frame.site);
            if (!check(thread.name == thread_name && site != session.sites.end() &&
                       site->second.name == "D3D12" && frame.duration_ns > 0,
                       "invalid D3D12 sample in viewer session")) return false;
        }
    }
    if (count == expected) return true;
    std::fprintf(stderr, "D3D12 WARP: expected %zu sample(s), got %zu\n", expected, count);
    return false;
}

HRESULT create_buffer(ID3D12Device* device, D3D12_HEAP_TYPE heap_type,
                      D3D12_RESOURCE_STATES initial_state, ID3D12Resource** out) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = heap_type;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = work_bytes;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                           initial_state, nullptr, IID_PPV_ARGS(out));
}

bool exercise(fs::Server& server) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> warp;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Resource> source, target;
    ComPtr<ID3D12Fence> gate, done;
    D3D12FrameTimer timer;
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (!check_hr(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())), "create DXGI factory") ||
        !check_hr(factory->EnumWarpAdapter(IID_PPV_ARGS(warp.GetAddressOf())), "enumerate system WARP") ||
        !check_hr(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0,
                                  IID_PPV_ARGS(device.GetAddressOf())), "create WARP device") ||
        !check_hr(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(queue.GetAddressOf())),
                  "create direct queue") ||
        !check_hr(device->CreateCommandAllocator(queue_desc.Type, IID_PPV_ARGS(allocator.GetAddressOf())),
                  "create command allocator") ||
        !check_hr(device->CreateCommandList(0, queue_desc.Type, allocator.Get(), nullptr,
                                            IID_PPV_ARGS(list.GetAddressOf())), "create command list") ||
        !check_hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(gate.GetAddressOf())),
                  "create gate fence") ||
        !check_hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(done.GetAddressOf())),
                  "create completion fence") ||
        !check_hr(create_buffer(device.Get(), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ,
                                source.GetAddressOf()), "create upload buffer") ||
        !check_hr(create_buffer(device.Get(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST,
                                target.GetAddressOf()), "create destination buffer")) return false;

    UINT64 frequency = 0;
    if (!check_hr(queue->GetTimestampFrequency(&frequency), "read queue timestamp frequency") ||
        !check(frequency != 0, "zero timestamp frequency") ||
        !check(timer.init(device.Get(), queue.Get()), "initialize frame timer")) return false;

    void* mapped = nullptr;
    const D3D12_RANGE no_reads{0, 0};
    if (!check_hr(source->Map(0, &no_reads, &mapped), "map upload buffer")) return false;
    std::memset(mapped, 0xa5, static_cast<std::size_t>(work_bytes));
    source->Unmap(0, nullptr);

    if (!check(timer.begin_frame(list.Get()), "begin GPU frame")) return false;
    list->CopyBufferRegion(target.Get(), 0, source.Get(), 0, work_bytes);
    if (!check(timer.end_frame(list.Get()), "end GPU frame and record resolve") ||
        !check_hr(list->Close(), "close measured command list") ||
        !check_hr(queue->Wait(gate.Get(), 1), "queue gate wait")) return false;

    ID3D12CommandList* lists[] = {list.Get()};
    queue->ExecuteCommandLists(1, lists);
    bool ok = check(timer.submitted(), "signal timer fence after submission");
    if (ok) {
        timer.poll();
        FS_MARKER(before_gpu);
        // The marker follows poll() on the SDK's same per-thread ring. Once
        // decoded, an accidentally emitted early sample could not be in flight.
        ok = check(timer.ready(), "timer unhealthy while gated") &&
             check(wait_for_marker(server, before_gpu), "viewer did not receive gated marker") &&
             check_samples(server.session(), 0);
    }

    // Always release the gate and drain, including after failed assertions.
    // If the queue cannot drain safely, fail the process without destroying
    // D3D12 objects that could still be referenced by submitted GPU work.
    if (!check_hr(gate->Signal(1), "open queue gate") ||
        !check_hr(queue->Signal(done.Get(), 1), "enqueue completion signal") ||
        !check(wait_for([&] { return done->GetCompletedValue() != 0; }), "queue completion timeout") ||
        !check(done->GetCompletedValue() == 1, "device lost while draining queue")) {
        std::fflush(stderr);
        std::_Exit(1);
    }
    if (!ok) return false;

    timer.poll();
    timer.poll(); // Repeated polling must not duplicate a completed sample.
    FS_MARKER(after_gpu);
    return check(timer.ready(), "timer unhealthy after timestamp readback") &&
           check(wait_for_marker(server, after_gpu), "viewer did not receive completion marker") &&
           check_samples(server.session(), 1);
}
} // namespace

int main() {
    fs::Server server;
    if (!check(server.listen(0) && server.port(), "open loopback listener") ||
        !check(fs_start("127.0.0.1", server.port(), thread_name) == 1, "start SDK")) return 1;

    const bool connected = wait_for([&] { server.poll(); return server.connected(); });
    FS_THREAD(thread_name);
    const bool ok = check(connected, "SDK-to-viewer handshake timeout") && exercise(server);
    fs_stop();
    if (ok) std::puts("D3D12 WARP: received one positive timestamp sample through viewer core");
    return ok ? 0 : 1;
}
