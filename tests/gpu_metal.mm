/* SPDX-License-Identifier: Apache-2.0 */
#include "framescope.h"
#include <cstdio>
#include <cstring>

static unsigned samples;
static uint64_t last_ns;
static bool correct_label;
static void observe(const char *name, uint64_t ns) {
    correct_label = std::strcmp(name, "Metal") == 0;
    last_ns = ns;
    ++samples;
}
#undef FS_GPU_FRAME
#define FS_GPU_FRAME(name, duration_ns) observe((name), (duration_ns))
#include "framescope_gpu_metal.h"

int main() {
    @autoreleasepool {
        using framescope::MetalFrameTimer;
        MetalFrameTimer timer(1);
        if (!timer.ready()) return 77;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) return 77;
        id<MTLCommandQueue> queue = [device newCommandQueue];
        id<MTLBuffer> storage = [device newBufferWithLength:4 * 1024 * 1024
                                                   options:MTLResourceStorageModeShared];
        if (!queue || !storage) return 1;
        if (timer.end_frame(nil)) return 2;

        id<MTLCommandBuffer> cb = [queue commandBuffer];
        id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
        if (!blit) return 3;
        [blit fillBuffer:storage range:NSMakeRange(0, storage.length) value:0x7f];
        [blit endEncoding];
        if (!timer.end_frame(cb) || timer.end_frame([queue commandBuffer])) return 4;
        timer.poll();
        if (samples) return 5;
        [cb commit];
        [cb waitUntilCompleted]; // test synchronization only; adapter never waits
        timer.poll();
        if (samples != 1 || !correct_label || last_ns == 0 || last_ns > UINT32_MAX) {
            std::fprintf(stderr, "samples=%u status=%ld duration=%llu ns\n",
                         samples, (long)cb.status, (unsigned long long)last_ns);
            return 6;
        }
        timer.poll();
        if (samples != 1 || timer.end_frame(cb)) return 7;

        id<MTLCommandBuffer> late = [queue commandBuffer];
        {
            MetalFrameTimer ending;
            if (!ending.end_frame(late)) return 8;
        }
        [late commit];
        [late waitUntilCompleted];
        if (samples != 1) return 9;
    }
    return 0;
}
