# Direct3D GPU frame timing adapters

The optional C++ headers `framescope_gpu_d3d9.h`, `framescope_gpu_d3d10.h`,
`framescope_gpu_d3d11.h` and `framescope_gpu_d3d12.h` use native Windows SDK
interfaces and publish frame durations through `FS_GPU_FRAME`. They measure
execution between two GPU timestamp commands, not CPU frame time, presentation
latency, utilization, or an aligned GPU/CPU timeline. The current event identifies
the API and is stamped when the CPU observes completion.

Include the relevant adapter in the application render integration. Build with
C++11 or newer and the corresponding Windows SDK graphics headers. Link the
application as it normally links Direct3D, and provide one FrameScope SDK
implementation translation unit as usual; the timing adapters call existing COM
interfaces and do not create graphics devices. If making the same translation
unit the SDK implementation, include FrameScope before any prior `windows.h`
that would otherwise pull in legacy Winsock headers.

## Direct3D 9, 10, 11

Keep one timer per device or immediate context and use it on the application’s
serialized render thread. For D3D11 pass the **immediate** context; deferred
contexts are rejected. For D3D9/10 pass the device.

```cpp
framescope::D3D11FrameTimer timer;
const bool timer_available = timer.init(immediate_context);
// Each frame, on the render thread:
if (timer_available) timer.poll();
const bool timed = timer_available && timer.begin_frame();
render_frame();
if (timed) timer.end_frame();
```

Begin opens a disjoint interval and records the start timestamp. End records the
second timestamp and closes the interval. D3D9 also issues a frequency query.
Each timer has four slots and declines new frames while all four are pending.
Polling reports samples in submission order without flushing or waiting; the host still needs to submit its ordinary
rendering work (e.g. Present). It skips disjoint, zero-frequency, reversed, and
unrepresentable samples. Failed query operations disable the instance; recreate
it after resetting or replacing the graphics device. D3D9 timestamp query
availability depends on the device/driver.

## Direct3D 12

Use one instance per queue with a matching single-node D3D12 device and **direct**
or **compute** queue. Initialization rejects a queue from another device;
recording rejects a command list of a different type or device. Record both
timestamp markers and their resolve on one
command list; submit that list normally, then immediately call `submitted()`
before starting another sample. Poll the timer once per render loop. Use the
same serialization for the timer and render submissions.

```cpp
framescope::D3D12FrameTimer timer;
const bool timer_available = timer.init(device, queue);
// After resetting/opening list, before recording measured work:
if (timer_available) timer.poll();
const bool timed = timer_available && timer.begin_frame(list);
record_frame_commands(list);
const bool resolved = timed && timer.end_frame(list);
// Close/submit through the host's existing error-checked path.
if (submit_to_queue(queue, list) && resolved) timer.submitted();
```

`submitted()` signals a private fence without waiting. A completed fence value is
required before mapping and reading the slot. Pending slots cannot be reused,
and completed samples are read in submission order.
If a sampled command list is abandoned or submission fails, do not call
`submitted()` for that list; after guaranteeing any recorded/queued timer
references are no longer in use, recreate the timer. **Ensure the queue has
finished all measured commands and discard unsubmitted lists referencing the
timer before destroying it.** The destructor intentionally does not block or
idle the queue. Copy queues, bundles, linked adapters, and durations across
separate command lists are not supported by this adapter. Handle device removal
using the host’s normal reset path.

API references:
[Direct3D 9 queries](https://learn.microsoft.com/en-us/windows/win32/direct3d9/queries),
[Direct3D 10 query types](https://learn.microsoft.com/en-us/windows/win32/api/d3d10/ne-d3d10-d3d10_query),
[Direct3D 11 query types](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ne-d3d11-d3d11_query),
[Direct3D 12 timing](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing),
[Direct3D 12 fence completion](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12fence-getcompletedvalue).
