/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMESCOPE_GPU_D3D10_H
#define FRAMESCOPE_GPU_D3D10_H
#include "framescope_gpu_d3d_common.h"
#include <d3d10.h>

namespace framescope {
class D3D10FrameTimer {
    struct Slot {
        ID3D10Query *first = nullptr, *last = nullptr, *disjoint = nullptr;
        bool pending = false;
        ~Slot() {
            d3d_detail::release(first); d3d_detail::release(last); d3d_detail::release(disjoint);
        }
    };
    static constexpr unsigned slot_count = 4;
    Slot slots_[slot_count];
    unsigned write_slot_ = 0, read_slot_ = 0;
    Slot* active_ = nullptr;
    bool initialized_ = false, healthy_ = false;
    template<class T> HRESULT result(ID3D10Query* q, T& value) noexcept {
        return q->GetData(&value, static_cast<UINT>(sizeof(T)), D3D10_ASYNC_GETDATA_DONOTFLUSH);
    }
public:
    D3D10FrameTimer() = default;
    D3D10FrameTimer(const D3D10FrameTimer&) = delete;
    D3D10FrameTimer& operator=(const D3D10FrameTimer&) = delete;
    bool init(ID3D10Device* device) noexcept {
        if (!device || initialized_) return false;
        initialized_ = true;
        D3D10_QUERY_DESC ts{D3D10_QUERY_TIMESTAMP, 0};
        D3D10_QUERY_DESC dj{D3D10_QUERY_TIMESTAMP_DISJOINT, 0};
        bool ok = true;
        for (auto& s : slots_) {
            if (FAILED(device->CreateQuery(&ts, &s.first)) ||
                FAILED(device->CreateQuery(&ts, &s.last)) ||
                FAILED(device->CreateQuery(&dj, &s.disjoint))) { ok = false; break; }
        }
        return healthy_ = ok;
    }
    bool ready() const noexcept { return healthy_; }
    bool begin_frame() noexcept {
        if (!healthy_ || active_) return false;
        auto& s = slots_[write_slot_];
        if (!s.pending) {
            s.disjoint->Begin(); s.first->End();
            active_ = &s;
            return true;
        }
        return false;
    }
    bool end_frame() noexcept {
        if (!healthy_ || !active_) return false;
        Slot* s = active_; active_ = nullptr;
        s->last->End(); s->disjoint->End();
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
            D3D10_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
            const auto a = result(s.first, begin), b = result(s.last, end);
            const auto c = result(s.disjoint, disjoint);
            if (FAILED(a) || FAILED(b) || FAILED(c)) { healthy_ = false; return; }
            if (a != S_OK || b != S_OK || c != S_OK) return;
            s.pending = false;
            read_slot_ = (read_slot_ + 1) % slot_count;
            const auto ns = disjoint.Disjoint ? 0 : d3d_detail::duration_ns(begin, end, disjoint.Frequency);
            if (ns) FS_GPU_FRAME("D3D10", ns);
        }
    }
};
}
#endif
