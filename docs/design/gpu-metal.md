# Optional Metal GPU frame timer

The Metal adapter is a separate header. The core FrameScope SDK remains C99
and C++98 compatible and does not depend on Metal. Use the adapter in a macOS
10.15+ Objective-C++ source file with C++11 or later, ARC and the Metal framework.

```objective-c++
#include "framescope_gpu_metal.h"

// Keep this on one render thread. The SDK session starts as usual.
framescope::MetalFrameTimer gpu_timer;

void submit_frame(id<MTLCommandBuffer> buffer) {
    // Finish encoding first. Register once, before committing.
    gpu_timer.poll();
    gpu_timer.end_frame(buffer);
    [buffer commit];
}
```

Continue to call `poll()` on the owner thread while drawing is idle if you want
to collect outstanding samples. No FrameScope call is made on the driver's
completion thread. Do not reuse the same timer across capture sessions unless
its previous buffers are drained; destroy/recreate it if you want to discard
old samples when you stop or restart a capture. Destruction does not wait for
in-flight work and late callbacks cannot access the destroyed timer.

The adapter measures **one command buffer**, not presentation latency or the
GPU time across separate command buffers. In a one-buffer-per-frame renderer,
mark that buffer for each frame. In a multi-buffer renderer, choose one
representative workload and interpret "Metal" as that workload's duration.
The adapter neither sums nor spans command buffers (including those on multiple
queues). It records the GPU timestamp difference in nanoseconds; the event's
horizontal position reflects CPU collection time, not the GPU start or end.

The adapter keeps eight sample slots by default (configurable, maximum 64;
zero disables it). Slots are reclaimed by `poll()` after completion or
release of abandoned buffers. If all are occupied, `end_frame()` returns
false; submit as usual. It does not insert GPU waits, allocate Metal queries,
commit the buffer, or make the application wait for a slot. Successful
completion with usable, positive timestamps is required to emit; failed or
unrepresentable timings are dropped. Call `end_frame()` at most once per
buffer, with the same thread owning submission and polling.

Apple API references:
[completion handler](https://developer.apple.com/documentation/metal/mtlcommandbuffer/addcompletedhandler(_:)?language=objc),
[GPUStartTime](https://developer.apple.com/documentation/metal/mtlcommandbuffer/gpustarttime?language=objc),
[GPUEndTime](https://developer.apple.com/documentation/metal/mtlcommandbuffer/gpuendtime?language=objc).

Portable test (time conversion, slot bounds, callback publication, abandoned
and late completions), from the repository root:

```sh
c++ -std=c++11 -pthread -Iinclude tests/gpu_metal.cpp -o /tmp/gpu-metal-state
/tmp/gpu-metal-state
```

On a Mac with Xcode command-line tools and a usable Metal device, run:

```sh
xcrun --sdk macosx clang++ -std=c++11 -fobjc-arc -fblocks -Iinclude \
  tests/gpu_metal.mm -framework Foundation -framework Metal -o /tmp/gpu-metal-smoke
/tmp/gpu-metal-smoke
```

The latter test uses a real blit buffer and verifies the adapter's emission
through a test sink. It returns 77 when no supported device/OS is available.
Only the test uses a GPU wait to make assertions deterministic.
