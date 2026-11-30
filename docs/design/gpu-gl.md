# Optional OpenGL GPU timing

`framescope_gpu_gl.h` is an application-side adapter over desktop OpenGL 3.3+
timestamp queries. It requires neither OpenGL headers nor a link dependency in
the SDK. It uses function pointers from the application's OpenGL loader and
does not depend on SDL. OpenGL ES is not supported by this adapter.

```cpp
#include <SDL3/SDL.h>
#include "framescope_gpu_gl.h"

static fs_gpu_gl_proc load_gl(const char *name, void *) {
    return reinterpret_cast<fs_gpu_gl_proc>(SDL_GL_GetProcAddress(name));
}
static const void *current_gl(void *) { return SDL_GL_GetCurrentContext(); }

// Initialize after making the render context current and starting FrameScope.
fs_gpu_gl_timer gpu{};
const bool timing = fs_gpu_gl_init(&gpu, load_gl, current_gl, nullptr) != 0;

// Each frame, on the same render thread and context:
if (timing) fs_gpu_gl_poll(&gpu);
const bool measured = timing && fs_gpu_gl_begin(&gpu);
render_frame();
if (measured) fs_gpu_gl_end(&gpu);
swap_buffers();

// Before destroying the context, while it is still current:
if (timing) fs_gpu_gl_destroy(&gpu);
```

The timer is caller-owned, must be zero-initialized, and must not be copied.
Use one timer per context and serialize all calls on its render thread.
The context callback returns a unique identity for the currently bound native
context, or null. Calls with a different context perform no GL operations.
Query names are not shared between contexts. If an owner context was destroyed
or has been irrecoverably lost, call `fs_gpu_gl_abandon` to clear the C state
without issuing GL commands. Do not abandon a functioning context.

The adapter uses a fixed ring of eight timestamp pairs (override
`FS_GPU_GL_SLOTS` consistently at compile time). The start and end commands
sample the GPU command stream; they can coexist with engine
`GL_TIME_ELAPSED` queries. Poll checks the oldest end timestamp for
`GL_QUERY_RESULT_AVAILABLE` before reading either result, and never calls
`glFinish`, flushes work, or spins waiting for readiness. GL calls still carry
driver overhead. If the ring fills, a frame is skipped rather than waited on.
A bound GL query buffer defers polling; it is not unbound or changed by
FrameScope. Poll after unbinding it. Query results that are zero-duration,
backwards (e.g. wrap), or wider than the protocol's positive 32-bit
nanosecond range are skipped. Poll reports valid samples submitted to the SDK,
not a delivery acknowledgment from the viewer.

Samples report GPU elapsed nanoseconds within the bracket. They are neither
CPU wall time nor a sum of independently measured draw times. The SDK uses
the CPU observation timestamp at poll time and does not correlate CPU and GPU
clock domains; GPU values should be graphed as a separate series, not overlaid
as precisely aligned execution spans. Render submissions for skipped frames,
paused captures, or a stalled driver may produce gaps. Timing queries are
compiled out with `FRAMESCOPE_DISABLED`.

Upstream reference: [Khronos ARB_timer_query](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_timer_query.txt).
