/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMESCOPE_GPU_METAL_H_INCLUDED
#define FRAMESCOPE_GPU_METAL_H_INCLUDED

/*
 * Optional macOS Metal adapter (Objective-C++11, ARC, Foundation and Metal).
 * Use a single owner thread per timer. After encoding one command buffer for
 * a frame, call end_frame(buffer) once before commit; call poll() periodically
 * on the owner thread to publish completed samples, without a GPU wait.
 */
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <memory>

namespace framescope {
namespace metal_detail {

inline uint32_t duration_ns(double start, double end) {
    // Ordered comparisons reject NaNs as well as missing/reversed timestamps.
    if (!(start > 0.0 && end > start)) return 0;
    const double ns = (end - start) * 1.0e9;
    if (!(ns >= 0.5 && ns < static_cast<double>(UINT32_MAX) + 0.5)) return 0;
    if (ns >= static_cast<double>(UINT32_MAX)) return UINT32_MAX;
    return static_cast<uint32_t>(ns + 0.5);
}

enum SlotStatus : unsigned { Free, Pending, Ready };
constexpr std::size_t max_samples = 64;

struct Slot {
    Slot() : status(Free), ns(0) {}
    std::atomic<unsigned> status;
    uint32_t ns;
};

struct Slots {
    Slot slots[max_samples];
};

// Each completion block owns a ticket; neither the timer nor the buffer is
// captured. If Metal releases an uncommitted buffer/block, discard its sample.
class Ticket {
public:
    Ticket(const std::shared_ptr<Slots> &slots, std::size_t index)
        : slots_(slots), index_(index), finished_(false) {}
    ~Ticket() { finish(0); }
    Ticket(const Ticket &) = delete;
    Ticket &operator=(const Ticket &) = delete;

    void finish(uint32_t ns) {
        // Called once by the driver, or at destruction if never completed.
        // The block holds a shared reference throughout its invocation.
        if (finished_) return;
        finished_ = true;
        Slot &slot = slots_->slots[index_];
        slot.ns = ns;
        slot.status.store(Ready, std::memory_order_release);
    }

private:
    std::shared_ptr<Slots> slots_;
    std::size_t index_;
    bool finished_;
};

class Samples {
public:
    explicit Samples(std::size_t limit)
        : slots_(limit ? std::make_shared<Slots>() : nullptr),
          limit_(limit < max_samples ? limit : max_samples) {}
    Samples(const Samples &) = delete;
    Samples &operator=(const Samples &) = delete;

    bool enabled() const { return limit_ != 0; }

    std::shared_ptr<Ticket> reserve() {
        for (std::size_t i = 0; i < limit_; ++i) {
            Slot &slot = slots_->slots[i];
            if (slot.status.load(std::memory_order_relaxed) != Free) continue;
            auto ticket = std::make_shared<Ticket>(slots_, i);
            slot.status.store(Pending, std::memory_order_relaxed);
            return ticket;
        }
        return {};
    }

    template <typename Emit>
    void poll(Emit emit) {
        for (std::size_t i = 0; i < limit_; ++i) {
            Slot &slot = slots_->slots[i];
            if (slot.status.load(std::memory_order_acquire) != Ready) continue;
            const uint32_t ns = slot.ns;
            slot.status.store(Free, std::memory_order_relaxed);
            if (ns) emit(ns);
        }
    }

private:
    std::shared_ptr<Slots> slots_;
    std::size_t limit_;
};

} // namespace metal_detail
} // namespace framescope

#if defined(__APPLE__) && defined(__OBJC__) && defined(__cplusplus)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#import <Metal/Metal.h>
#include "framescope.h"

namespace framescope {

class MetalFrameTimer {
public:
    explicit MetalFrameTimer(std::size_t max_in_flight = 8)
#ifdef FRAMESCOPE_DISABLED
        { (void)max_in_flight; }
#else
        : samples_(supports_timestamps() ? max_in_flight : 0) {}
#endif
    MetalFrameTimer(const MetalFrameTimer &) = delete;
    MetalFrameTimer &operator=(const MetalFrameTimer &) = delete;

    bool ready() const {
#ifdef FRAMESCOPE_DISABLED
        return false;
#else
        return samples_.enabled();
#endif
    }

    // Does not commit or retain command_buffer. Always commit or release an
    // accepted buffer to let the slot be reclaimed on a subsequent poll().
    bool end_frame(id<MTLCommandBuffer> command_buffer) {
#ifndef FRAMESCOPE_DISABLED
        if (!ready() || !command_buffer || command_buffer.status >= MTLCommandBufferStatusCommitted)
            return false;
        if (@available(macOS 10.15, *)) {
            const auto ticket = samples_.reserve();
            if (!ticket) return false;
            [command_buffer addCompletedHandler:^(id<MTLCommandBuffer> buffer) {
                uint32_t ns = 0;
                if (buffer.status == MTLCommandBufferStatusCompleted) {
                    if (@available(macOS 10.15, *))
                        ns = metal_detail::duration_ns(buffer.GPUStartTime, buffer.GPUEndTime);
                }
                ticket->finish(ns);
            }];
            return true;
        }
#else
        (void)command_buffer;
#endif
        return false;
    }

    void poll() {
#ifndef FRAMESCOPE_DISABLED
        samples_.poll([](uint32_t ns) { FS_GPU_FRAME("Metal", static_cast<uint64_t>(ns)); });
#endif
    }

private:
#ifndef FRAMESCOPE_DISABLED
    static bool supports_timestamps() {
        if (@available(macOS 10.15, *)) return true;
        return false;
    }
    metal_detail::Samples samples_;
#endif
};

} // namespace framescope
#endif  // TARGET_OS_OSX
#endif  // Apple Objective-C++
#endif  // FRAMESCOPE_GPU_METAL_H_INCLUDED
