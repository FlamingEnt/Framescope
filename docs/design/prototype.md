# Technical design: initial CPU prototype

## Priorities

Follow Dresscode's timeline-first workflow rather than duplicating its UI. [Dresscode/Voxagon](http://voxagon.se/), [Remotery](https://github.com/Celtoys/Remotery) and [Tracy](https://github.com/wolfpld/tracy) are references, not linked dependencies or sources of copied code. The data path is SDK → TCP → parser/session model → renderer; the demo exercises the same SDK public API as an integration would.

## Data path

- After first use, each thread is the sole producer of a bounded SPSC ring; the collector is the sole consumer. First-use thread and source registration can lock. Steady-state recording does not perform socket operations. A full ring drops instead of blocking and increments a count.
- Use the platform monotonic clock (POSIX monotonic clock or Windows performance counter), serialized in ns. Platform atomics/TLS bridge C99/C++98 because neither standard provides atomics or thread-local storage. Keep limits fixed initially and put expensive UI/statistics work in the viewer.
- Use biased ownership: one collector owns the outbound connection, then announces the session, declares metadata before use and sends batches. The viewer polls a nonblocking loopback listener. This deliberately favors local development; remote authentication, encryption and multi-client support are not in scope.
- The receiver validates the wire, maintains a stack per thread, exposes frame and counter history and drops incompatible partial scopes at data gaps. The GUI keeps a dockable connection/summary/timeline/inspection workspace; numerical plots use ImPlot and the timeline is drawn via ImDrawList.
- The app can start before or after the viewer. Reconnect is intentionally lossy and does not promise capture continuity. Capture controls are asynchronous. Shutdown does not provide durable delivery. Begin/end calls surrounding a capture or transport boundary cannot be assumed to pair.

## Acceptance

Tests cover disabled argument evaluation, historical language integration, FIFO and concurrent recording, literal wire decoding, malformed framing, control messages, socket disconnect/reconnect, and live SDK-to-viewer sample events. Desktop smoke confirms creation and rendering of a real GL context only where executed. Targeted Windows, Linux and macOS builds are configured in CI; successful checks, not the configured matrix, determine support claims. No overhead target has been established.

## Validation record for the initial branch

- Linux, GCC 14.2: release headless and debug full-viewer CTest each passed all eight tests. The headless coverage includes real SDK traffic over loopback and stream recovery after a forced disconnect.
- Linux, SDL offscreen with the Mesa software renderer: three OpenGL frames rendered. A separate GUI smoke run connected the actual 40-frame demo and rendered five named threads, hundreds of closed zones, frames, counters and markers. This is not a manual keyboard/mouse or hardware GPU test. The host lacks X11 development headers; the local offscreen build used `-DSDL_UNIX_CONSOLE_BUILD=ON`, not a project default.
- The microbenchmark samples timestamp + ring push + pop in a single thread. It does not estimate deployed scope cost, network overhead, sustained capacity, or frame-time impact.
- Windows and macOS runtime verification is pending; the matrix is not evidence of compatibility until checks pass.
