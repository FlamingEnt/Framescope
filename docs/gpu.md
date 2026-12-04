# GPU frame instrumentation

GPU timing is opt-in and application-side. Keep your existing CPU markers
(`FS_FRAME()`) and bracket the corresponding renderer work with a native
adapter. Call the adapter's polling function from the owning renderer, on
subsequent frames. It publishes each valid duration through the normal SDK.
You can also publish an existing renderer measurement directly with
`FS_GPU_FRAME("My graphics queue", duration_ns)`.

The viewer's **Frames and counters** panel shows measured GPU duration in
milliseconds. Its x-axis is when the CPU observed the available GPU result.
No CPU/GPU clock calibration, present-to-display latency, or automatic swap
chain instrumentation is implied. Samples can arrive late or be skipped
when a driver does not offer valid timestamps or an adapter's pool fills.
GPU events require a GPU-capable viewer; CPU-only sessions are unchanged.

| Renderer | Device timing | Integration |
|---|---|---|
| OpenGL 3.3+ (desktop) | Paired timestamp queries on the owning context | [OpenGL](design/gpu-gl.md) |
| Direct3D 9, 10, 11 | Timestamp pairs checked against frequency/disjoint queries | [Direct3D](design/gpu-d3d.md) |
| Direct3D 12 | Timestamp query heap, readback buffer and asynchronous queue fence | [Direct3D](design/gpu-d3d.md) |
| Vulkan | Timestamp query pool and fenced readback on a queue family with timestamp support | [Vulkan](design/gpu-vulkan.md) |
| Metal | Completed command buffer GPU start/end time; one command buffer per measured frame | [Metal](design/gpu-metal.md) |

A stream is identified by its source site and reporting thread. The stock
adapters label results by API. To keep multiple contexts or queues using the
same adapter distinct, report them on separate named SDK threads where
their ownership rules allow it. Alternatively use native measurements and
distinct `FS_GPU_FRAME` callsites. Never sum overlapping intervals as if they
were sequential GPU work.

The core header and its C99/C++98 integration remain independent of all
graphics SDKs. The native adapters have their own platform/compiler
requirements. For builds without profiling, omit the optional adapter calls
along with defining `FRAMESCOPE_DISABLED` consistently in the project.

## Validation

`-DFRAMESCOPE_TEST_NATIVE_GPU=ON` builds the available platform tests. The
standard headless suite does not require native graphics SDKs. Linux CI
exercises the OpenGL query-to-desktop-viewer path with software rendering
and can exercise Vulkan on a compatible installed device or software ICD.
Windows fixtures check compile/link and inactive behavior for D3D9–12.
The headless D3D12 WARP test also submits a buffer copy, checks that no
timing sample arrives while the queue is gated, and verifies exactly one
positive D3D12 sample reaches the viewer core after timestamp readback.
It requires the built-in Windows software adapter and is not a physical
GPU timing or performance test. The macOS smoke needs a Metal device and
skips if the runtime cannot expose one. Check CI for actual platform results;
driver-specific and physical-GPU validation is separate.
