# GPU Frame Tracking Implementation Plan

**Goal:** Measure device frame intervals and display them separately from CPU frame cadence.

**Architecture:** Extend the existing 16-byte event record with an opt-in GPU duration kind. Keep graphics API calls in standalone, explicitly integrated adapters. Observe native query results asynchronously and publish via the same SDK/collector.

**Spec:** [GPU frame tracking design](../../design/gpu-frame-tracking.md).

- Add end-to-end duration, unsigned range, malformed input, reconnect and disabled-instrumentation tests.
- Add the SDK event, decoder history and GPU chart with observation-clock labeling.
- Implement and test bounded native adapters for OpenGL, D3D9–12, Vulkan and Metal.
- Enable native compile/test smoke on appropriate CI platforms, and run the real desktop graph with a timed OpenGL producer.
- Document renderer ownership, query lifetimes, capability checks, and gaps between software-renderer, compile-only, and physical GPU validation.
