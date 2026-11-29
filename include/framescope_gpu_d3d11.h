/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMESCOPE_GPU_D3D11_H
#define FRAMESCOPE_GPU_D3D11_H
#include "framescope_gpu_d3d_common.h"
#include <d3d11.h>

namespace framescope {
class D3D11FrameTimer {
    struct Slot {
        ID3D11Query *first = nullptr, *last = nullptr, *disjoint = nullptr;
        bool pending = false;
        ~Slot() {
            d3d_detail::release(first); d3d_detail::release(last); d3d_detail::release(disjoint);
        }
    };
    static constexpr unsigned slot_count = 4;
    Slot slots_[slot_count];
    unsigned write_slot_ = 0, read_slot_ = 0;
    Slot* active_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    bool initialized_ = false, healthy_ = false;
    template<class T> HRESULT result(ID3D11Query* q, T& value) noexcept {
        return context_->GetData(q, &value, static_cast<UINT>(sizeof(T)), D3D11_ASYNC_GETDATA_DONOTFLUSH);
    }
public:
    D3D11FrameTimer() = default;
    ~D3D11FrameTimer() { d3d_detail::release(context_); }
    D3D11FrameTimer(const D3D11FrameTimer&) = delete;
    D3D11FrameTimer& operator=(const D3D11FrameTimer&) = delete;
    bool init(ID3D11DeviceContext* context) noexcept {
        if (initialized_ || !context || context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        initialized_ = true;
        context_ = context; context_->AddRef();
        ID3D11Device* device = nullptr;
        context->GetDevice(&device);
        if (!device) return false;
        D3D11_QUERY_DESC ts{D3D11_QUERY_TIMESTAMP, 0};
        D3D11_QUERY_DESC dj{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        bool ok = true;
        for (auto& s : slots_) {
            if (FAILED(device->CreateQuery(&ts, &s.first)) ||
                FAILED(device->CreateQuery(&ts, &s.last)) ||
                FAILED(device->CreateQuery(&dj, &s.disjoint))) { ok = false; break; }
        }
        device->Release();
        return healthy_ = ok;
    }
    bool ready() const noexcept { return healthy_; }
    bool begin_frame() noexcept {
        if (!healthy_ || active_) return false;
        auto& s = slots_[write_slot_];
        if (!s.pending) {
            context_->Begin(s.disjoint); context_->End(s.first);
            active_ = &s;
            return true;
        }
        return false;
    }
    bool end_frame() noexcept {
        if (!healthy_ || !active_) return false;
        Slot* s = active_; active_ = nullptr;
        context_->End(s->last); context_->End(s->disjoint);
        s->pending = true;
        write_slot_ = (write_slot_ + 1) % slot_count;
        return true;
    }
    void poll() noexcept {
        if (!healthy_) return;
        for (unsigned i = 0; i < slot_count; ++i) {
            auto& s = slots_[read_slot_];
            if (!s.pending) return;
            UINT64 begin = 0, end = 0;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
            const auto a = result(s.first, begin), b = result(s.last, end);
            const auto c = result(s.disjoint, disjoint);
            if (FAILED(a) || FAILED(b) || FAILED(c)) { healthy_ = false; return; }
            if (a != S_OK || b != S_OK || c != S_OK) return;
            s.pending = false;
            read_slot_ = (read_slot_ + 1) % slot_count;
            const auto ns = disjoint.Disjoint ? 0 : d3d_detail::duration_ns(begin, end, disjoint.Frequency);
            if (ns) FS_GPU_FRAME("D3D11", ns);
        }
    }
};
}
#endif
