# SDK integration

Keep `framescope.h` with your source. Define `FRAMESCOPE_IMPLEMENTATION` once, before the include, in a C99 translation unit (or in a C++ translation unit when supported by your compiler). On POSIX, set `_POSIX_C_SOURCE=200809L` from the build before including system headers and link threads as appropriate (e.g. `-pthread` on Linux). On Windows, link `ws2_32`; current compiler support assumes MSVC-compatible Windows intrinsics or GCC/Clang atomics on POSIX. No dependency on the desktop libraries.

```c
#define FRAMESCOPE_IMPLEMENTATION
#include "framescope.h"

int main(void) {
    if (!fs_start("127.0.0.1", 4711, "Example game")) return 1;
    FS_THREAD("Main");
    FS_FRAME();
    FS_SCOPE("Simulation") {
        FS_BEGIN("Physics");
        FS_COUNTER("Contacts", 42);
        FS_MARKER("Step ready");
        FS_END();
    }
    FS_FRAME();
    fs_stop();
    return 0;
}
```

In C++, use `FS_SCOPE("Simulation");` inside a lexical block. Its RAII guard ends the zone on normal exit and during exception unwinding. The portable C99 version uses a one-shot loop: let the block run to completion; do not use `break`, `return` or `goto` to leave it early. Use explicit begin/end pairs on the same thread where more control is needed. Use one scope macro per source line and braces around the C++ body in conditionals.

Use a numeric IPv4 address or `localhost`; no DNS resolution is performed. One controller owns start/stop; stop and join the instrumented workers before stopping the collector. The default build supports 64 registered threads per SDK run, 4,096 source definitions per process, and a 2,048-event ring per thread. Registrations are not reclaimed while the SDK runs.

Keep names stable for a given source location (literals are the simplest choice). Counters are signed **32-bit integers**. `FS_FRAME()` inserts a delimiter; adjacent frame markers on the same thread determine duration. `FS_THREAD()` labels the calling thread. Labels and source paths may appear in the viewer; avoid instrumenting sensitive names and consider your compiler's file-prefix mapping options.

Define `FRAMESCOPE_DISABLED` consistently in every translation unit for release builds where profiling is not desired. Disabled macros don't evaluate arguments, `fs_start` becomes a successful no-op, and no thread or socket is created. Keep the C scope body independent of whether profiling is enabled.

## GPU frame samples

The optional adapters in [GPU instrumentation](gpu.md) measure device time without adding graphics dependencies to the CPU SDK. If you already collect native GPU timing, publish it with `FS_GPU_FRAME("Graphics", elapsed_ns)` after the result is ready. Give each callsite a stable label. Valid durations are 1–4,294,967,295 ns; all others are ignored. The graph's horizontal coordinate is when the result is read on the CPU, not when the GPU started the frame. Update both SDK and viewer before enabling GPU events.
