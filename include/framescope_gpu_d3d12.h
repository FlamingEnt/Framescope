/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMESCOPE_GPU_D3D12_H
#define FRAMESCOPE_GPU_D3D12_H
#include "framescope_gpu_d3d_common.h"
#include <d3d12.h>
#include <cstring>

namespace framescope {
class D3D12FrameTimer {
    static constexpr UINT slot_count = 4;
    static constexpr UINT no_slot = slot_count;
    static constexpr UINT64 slot_bytes = 2 * sizeof(UINT64);
    IUnknown* device_identity_ = nullptr;
    ID3D12CommandQueue* queue_ = nullptr;
    ID3D12QueryHeap* heap_ = nullptr;
    ID3D12Resource* readback_ = nullptr;
    ID3D12Fence* fence_ = nullptr;
    ID3D12GraphicsCommandList* list_ = nullptr;
    UINT64 pending_[slot_count]{};
    UINT64 next_signal_ = 1, frequency_ = 0;
    UINT active_ = no_slot, write_slot_ = 0, read_slot_ = 0;
    bool ended_ = false, initialized_ = false, healthy_ = false;

    bool fail() noexcept { healthy_ = false; return false; }
    bool matches_device(ID3D12DeviceChild* child) const noexcept {
        IUnknown* owner = nullptr;
        const bool same = SUCCEEDED(child->GetDevice(IID_PPV_ARGS(&owner))) &&
                          owner == device_identity_;
        d3d_detail::release(owner);
        return same;
    }

public:
    D3D12FrameTimer() = default;
    D3D12FrameTimer(const D3D12FrameTimer&) = delete;
    D3D12FrameTimer& operator=(const D3D12FrameTimer&) = delete;
    // The owner must idle the queue or prove all timer work complete first.
    ~D3D12FrameTimer() {
        d3d_detail::release(fence_); d3d_detail::release(readback_);
        d3d_detail::release(heap_); d3d_detail::release(queue_);
        d3d_detail::release(device_identity_);
    }
    bool init(ID3D12Device* device, ID3D12CommandQueue* queue) noexcept {
        if (initialized_ || !device || !queue) return false;
        const auto type = queue->GetDesc().Type;
        if (type != D3D12_COMMAND_LIST_TYPE_DIRECT && type != D3D12_COMMAND_LIST_TYPE_COMPUTE)
            return false;
        initialized_ = true;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&device_identity_))) ||
            !matches_device(queue)) return false;
        queue_ = queue; queue_->AddRef();
        // Support a single-node device only; no cross-node query storage.
        if (device->GetNodeCount() != 1 ||
            FAILED(queue_->GetTimestampFrequency(&frequency_)) || !frequency_) return false;

        D3D12_QUERY_HEAP_DESC q{};
        q.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        q.Count = 2 * slot_count;
        q.NodeMask = 0;
        if (FAILED(device->CreateQueryHeap(&q, IID_PPV_ARGS(&heap_)))) return false;

        D3D12_HEAP_PROPERTIES h{};
        h.Type = D3D12_HEAP_TYPE_READBACK;
        h.CreationNodeMask = 1;
        h.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC r{};
        r.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        r.Width = slot_bytes * slot_count;
        r.Height = 1;
        r.DepthOrArraySize = 1;
        r.MipLevels = 1;
        r.Format = DXGI_FORMAT_UNKNOWN;
        r.SampleDesc.Count = 1;
        r.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &r,
                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback_)))) return false;
        if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) return false;
        return healthy_ = true;
    }

    bool ready() const noexcept { return healthy_; }
    bool begin_frame(ID3D12GraphicsCommandList* list) noexcept {
        if (!healthy_ || !list || active_ != no_slot || pending_[write_slot_] ||
            list->GetType() != queue_->GetDesc().Type || !matches_device(list)) return false;
        active_ = write_slot_;
        list_ = list;
        list_->EndQuery(heap_, D3D12_QUERY_TYPE_TIMESTAMP, 2 * active_);
        return true;
    }
    bool end_frame(ID3D12GraphicsCommandList* list) noexcept {
        if (!healthy_ || active_ == no_slot || ended_ || list != list_) return false;
        const UINT i = active_;
        list->EndQuery(heap_, D3D12_QUERY_TYPE_TIMESTAMP, 2 * i + 1);
        list->ResolveQueryData(heap_, D3D12_QUERY_TYPE_TIMESTAMP, 2 * i, 2,
                               readback_, slot_bytes * i);
        ended_ = true;
        return true;
    }
    // Call immediately after submitting the measured list on queue_.
    bool submitted() noexcept {
        if (!healthy_ || !ended_ || active_ == no_slot) return false;
        if (next_signal_ == UINT64_MAX || FAILED(queue_->Signal(fence_, next_signal_))) return fail();
        pending_[active_] = next_signal_++;
        write_slot_ = (write_slot_ + 1) % slot_count;
        active_ = no_slot; ended_ = false; list_ = nullptr;
        return true;
    }
    void poll() noexcept {
        if (!healthy_) return;
        const UINT64 complete = fence_->GetCompletedValue();
        if (complete == UINT64_MAX) { fail(); return; }
        for (UINT processed = 0; processed < slot_count; ++processed) {
            const UINT i = read_slot_;
            if (!pending_[i] || pending_[i] > complete) return;
            const SIZE_T start = static_cast<SIZE_T>(slot_bytes * i);
            const D3D12_RANGE range{start, start + static_cast<SIZE_T>(slot_bytes)};
            const D3D12_RANGE no_writes{0, 0};
            void* mapped = nullptr;
            if (FAILED(readback_->Map(0, &range, &mapped))) { fail(); return; }
            UINT64 ticks[2]{};
            std::memcpy(ticks, static_cast<const unsigned char*>(mapped) + start, sizeof(ticks));
            readback_->Unmap(0, &no_writes);
            pending_[i] = 0;
            read_slot_ = (read_slot_ + 1) % slot_count;
            const auto ns = d3d_detail::duration_ns(ticks[0], ticks[1], frequency_);
            if (ns) FS_GPU_FRAME("D3D12", ns);
        }
    }
};
}
#endif
