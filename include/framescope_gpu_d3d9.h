/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMESCOPE_GPU_D3D9_H
#define FRAMESCOPE_GPU_D3D9_H
#include "framescope_gpu_d3d_common.h"
#include <d3d9.h>

namespace framescope {
class D3D9FrameTimer {
    struct Slot {
        IDirect3DQuery9 *first = nullptr, *last = nullptr, *frequency = nullptr, *disjoint = nullptr;
        bool pending = false;
        ~Slot() {
            d3d_detail::release(first); d3d_detail::release(last);
            d3d_detail::release(frequency); d3d_detail::release(disjoint);
        }
    };
    static constexpr unsigned slot_count = 4;
    Slot slots_[slot_count];
    unsigned write_slot_ = 0, read_slot_ = 0;
    Slot* active_ = nullptr;
    bool initialized_ = false, healthy_ = false;
    bool fail() noexcept { healthy_ = false; return false; }
    template<class T> static HRESULT result(IDirect3DQuery9* q, T& value) noexcept {
        return q->GetData(&value, static_cast<DWORD>(sizeof(T)), 0); // never flush
    }
public:
    D3D9FrameTimer() = default;
    D3D9FrameTimer(const D3D9FrameTimer&) = delete;
    D3D9FrameTimer& operator=(const D3D9FrameTimer&) = delete;
    bool init(IDirect3DDevice9* device) noexcept {
        if (initialized_ || !device) return false;
        initialized_ = true;
        for (auto& s : slots_) {
            if (FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.first)) ||
                FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.last)) ||
                FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &s.frequency)) ||
                FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.disjoint))) return false;
        }
        return healthy_ = true;
    }
    bool ready() const noexcept { return healthy_; }
    bool begin_frame() noexcept {
        if (!healthy_ || active_) return false;
        auto& s = slots_[write_slot_];
        if (!s.pending) {
            if (FAILED(s.disjoint->Issue(D3DISSUE_BEGIN)) ||
                FAILED(s.first->Issue(D3DISSUE_END))) return fail();
            active_ = &s;
            return true;
        }
        return false;
    }
    bool end_frame() noexcept {
        if (!healthy_ || !active_) return false;
        Slot* s = active_; active_ = nullptr;
        if (FAILED(s->last->Issue(D3DISSUE_END)) ||
            FAILED(s->frequency->Issue(D3DISSUE_END)) ||
            FAILED(s->disjoint->Issue(D3DISSUE_END))) return fail();
        s->pending = true;
        write_slot_ = (write_slot_ + 1) % slot_count;
        return true;
    }
    void poll() noexcept {
        if (!healthy_) return;
        for (unsigned i = 0; i < slot_count; ++i) {
            auto& s = slots_[read_slot_];
            if (!s.pending) return;
            UINT64 begin = 0, end = 0, frequency = 0;
            BOOL disjoint = FALSE;
            const auto a = result(s.first, begin), b = result(s.last, end);
            const auto c = result(s.frequency, frequency), d = result(s.disjoint, disjoint);
            if (FAILED(a) || FAILED(b) || FAILED(c) || FAILED(d)) { fail(); return; }
            if (a != S_OK || b != S_OK || c != S_OK || d != S_OK) return;
            s.pending = false;
            read_slot_ = (read_slot_ + 1) % slot_count;
            const auto ns = disjoint ? 0 : d3d_detail::duration_ns(begin, end, frequency);
            if (ns) FS_GPU_FRAME("D3D9", ns);
        }
    }
};
}
#endif
