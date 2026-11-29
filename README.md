# FrameScope

FrameScope is a lightweight live CPU and GPU frame profiler with a single-header C99 SDK and a timeline-first C++17 desktop viewer. This is an initial prototype, not a replacement for a production profiler.

## Build and try it

To instrument your own application, you need only [framescope.h](include/framescope.h). The demo and viewer use CMake 3.21+ and C/C++ compilers; the desktop build fetches pinned SDL3, Dear ImGui (docking) and ImPlot sources. It needs an OpenGL 3.3-capable driver. On Debian/Ubuntu, install compiler tools, CMake, and the SDL/OpenGL development prerequisites (see [CI](.github/workflows/ci.yml)). Use a recent Visual Studio C/C++ toolchain on Windows or Xcode command-line tools on macOS.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

./build/viewer/framescope_viewer
# Another terminal; the default capture lasts roughly ten seconds:
./build/framescope_demo --frames 900
```

With a multi-config generator, executables are in the corresponding `Release` directories (and have `.exe` extensions on Windows). The viewer listens on IPv4 loopback port 4711 by default. Pass the same `--port` to both processes to use another port. In the viewer, zoom with the mouse wheel, pan with right-button drag, and click a zone to inspect it. The demo includes nested zones, counters, periodic spikes and separate Game, Rendering, Physics and worker threads.

Python 3 is optional locally and enables the SDK transport/concurrency test. For a no-download headless build and test, configure with `-DFRAMESCOPE_BUILD_VIEWER=OFF`; this still exercises the actual viewer network/parser core and demo.

## GPU frame timing

The viewer's **Frames and counters** panel shows GPU device duration separately from CPU frame cadence. FrameScope includes opt-in renderer integrations for OpenGL, Direct3D 9/10/11/12, Vulkan, and Metal. The CPU-only demo does not create a GPU workload. See [GPU instrumentation](docs/gpu.md) for integration and validation details.

## Instrument an application

Define `FRAMESCOPE_IMPLEMENTATION` before including the header in **one** translation unit. Call `fs_start("127.0.0.1", 4711, "My game")` before starting instrumented threads; join those threads before `fs_stop()`. A disconnected viewer is not an error for the game. The collector reconnects in the background.

See [SDK integration](docs/sdk.md), [wire protocol](docs/protocol.md), [technical design](docs/design/prototype.md), and [backlog](docs/backlog.md). FrameScope code is [Apache-2.0](LICENSE); fetched dependencies retain their own licenses.
