# Vulkan GPU frame timing

Include `framescope_gpu_vulkan.h` in an instrumented Vulkan application.
This opt-in C99 header uses Vulkan 1.0 entry points from the standard loader.
The FrameScope CPU SDK and viewer do not depend on Vulkan. Compile the SDK
implementation in one separate translation unit as usual; link the application
against Vulkan (e.g. CMake `Vulkan::Vulkan`). Use Vulkan headers with prototypes
enabled. C++ applications may call the same API. With
`FRAMESCOPE_DISABLED` consistently defined in the application, initialization
returns `VK_ERROR_FEATURE_NOT_PRESENT` and the adapter issues no Vulkan calls.

## Integration contract

- Zero-initialize one `fs_vk_frame_timer` per device/queue you plan to measure.
  Do not copy a live timer. It is host-thread-confined or externally
  synchronized. `fs_vk_init` takes the actual device properties from
  `vkGetPhysicalDeviceProperties` and the chosen command queue's family
  properties from `vkGetPhysicalDeviceQueueFamilyProperties`. The family
  must support graphics or compute and timestamp queries. Choose a capacity
  from 1 to 16, typically the application's frame-in-flight count. A full
  timer skips new instrumentation; it does not block or overwrite a slot.
- Reserve with `fs_vk_begin_frame(timer, cmd)` in the primary command buffer
  being recorded, outside any render pass or dynamic rendering, just before
  the workload. A nonzero return is the frame token. After that workload,
  finish it with `fs_vk_end_frame(timer, token, cmd)` in the **same** command
  buffer, outside rendering. Record and submit each instrumented buffer once.
  This version does not bracket a frame across command buffers, queues, or
  devices.
- Submit the command buffer as usual, associating an unsignaled application
  fence with that submission. **Only after the submit succeeds**, call
  `fs_vk_mark_submitted(timer, token, fence)` with that exact fence. Never
  attach a fence that can signal before both timestamp commands complete,
  or a stale fence from a previous submission. Keep it alive and do not
  reset or resubmit it until the adapter releases the frame. The adapter
  does not create or destroy submission fences.
- In later frames, call `fs_vk_poll_frame(timer, token, &ns)` before the
  application's normal fence reuse. `FS_VK_POLL_PENDING` means try again;
  `FS_VK_POLL_SAMPLE` and `FS_VK_POLL_DROPPED` prove completion and release
  the slot. Only `SAMPLE` writes `ns` and offers a GPU sample to the CPU
  SDK; normal SDK suppression or transport drops still apply.
  `FS_VK_POLL_INVALID` means the token is stale, unknown or not submitted.
  `FS_VK_POLL_FENCE_ERROR` means completion was not established; the slot
  remains held, and you should follow your application's Vulkan error
  handling.
- If recording or submission is canceled, reset/discard the commands before
  `fs_vk_abandon_frame`. You can also abandon a submitted token after proving
  queue completion by external synchronization. In either case guarantee
  that no retained command buffer can replay its query operations. An
  unsuccessful submit is not on its own sufficient proof after device loss.
  `fs_vk_destroy` never waits and returns 0 if a slot is held. Collect or
  safely abandon outstanding frames before destroying the timer/device.

For example, in a loop that already waits or polls its own fences and records one
primary command buffer per frame:

```c
/* One-time setup, after finding the queue and creating the device. */
fs_vk_frame_timer timer = {0};
VkResult init = fs_vk_init(&timer, device, &device_props, &queue_family_props, 3);
/* If init != VK_SUCCESS continue rendering without GPU timing. */

/* Recording, outside render scopes. */
uint64_t token = fs_vk_begin_frame(&timer, command_buffer);
record_render_work(command_buffer);
if (token) fs_vk_end_frame(&timer, token, command_buffer);
/* End command buffer and construct a submission as usual. */
if (submit_frame(queue, command_buffer, unsignaled_frame_fence) == VK_SUCCESS) {
    if (token) fs_vk_mark_submitted(&timer, token, unsignaled_frame_fence);
} else {
    /* Handle submission failure. Abandon only after making the commands
       unreachable or otherwise proving they cannot execute. */
}

/* Later; before resetting or reusing this frame's fence. */
if (token) {
    fs_vk_poll_result ready = fs_vk_poll_frame(&timer, token, NULL);
    /* Handle pending/error without reusing the fence. For SAMPLE or DROPPED,
       the timer is finished with it. */
}
```

## Measurement and validation

Each slot owns two queries. Reset and write at `TOP_OF_PIPE` before the measured
commands, then write at `BOTTOM_OF_PIPE` after them. That is a **queue elapsed
interval**, not presentation latency, utilization, or globally synchronized
GPU time. The adapter polls `vkGetFenceStatus` first: availability alone can
reflect the previous use of a query whose recorded reset has **not** executed.
Only a signaled fence from this submission proves the reset and timestamp
commands are complete. Host retrieval uses 64-bit results with neither WAIT nor
PARTIAL. The adapter itself contains no Vulkan wait calls.

The unsigned timestamp difference is masked to the queue family's
`timestampValidBits`, allowing modulo wrap in an interval shorter than a
full timestamp cycle. The difference is multiplied by
`timestampPeriod` (nanoseconds per tick), rounded to the nearest integer
nanosecond, and emitted as `FS_GPU_FRAME("Vulkan", duration_ns)`. Durations
that round to zero or do not fit the wire's unsigned 32-bit nanosecond
range are skipped.
The sample's wire timestamp is the CPU's observation time, not either GPU
timestamp.

Fixtures in `tests/gpu_vulkan.mock.c` test bounded pending state, reset/write
ordering, fence-before-results, wrap, fractional period, overflow, cancellation,
stale tokens, and disabled instrumentation. `tests/gpu_vulkan.runtime.c`
runs a Vulkan queue/fence smoke test wrapping a buffer fill with timestamp
queries. It skips (exit 77) without a suitable ICD. Software Vulkan validates
API flow and data collection, not physical GPU timing accuracy.

Specification: [timestamp queries](https://docs.vulkan.org/spec/latest/chapters/queries.html),
[queue family timestamp bits](https://docs.vulkan.org/refpages/latest/refpages/source/VkQueueFamilyProperties.html),
[command reset scope](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdResetQueryPool.html),
[query availability and stale results](https://docs.vulkan.org/refpages/latest/refpages/source/vkGetQueryPoolResults.html),
[timestamp period](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceLimits.html).
