# FrameScope TCP protocol v1

The instrumented process initiates TCP; the desktop viewer listens on IPv4 loopback by default. One instrumented process per viewer is supported. The transport is neither encrypted nor authenticated. Do not expose this prototype to untrusted hosts.

Every packet starts with 12 bytes: ASCII **FSCP**, little-endian `u16 version` (1), little-endian `u16 type`, and little-endian `u32 payload length` (at most 65,536, excluding the header). Integer fields have no alignment padding; implementations must serialize explicitly rather than copy structs. TCP boundaries do not align with packet boundaries.

| Type | Direction | Payload |
|---|---|---|
| 1 HELLO | SDK → viewer | `u64 ticks_per_second`, `u64 origin_tick`, then session name (0–255 bytes). SDK v1 emits 1,000,000,000 ticks/sec. |
| 2 THREAD | SDK → viewer | `u32 thread_id` (nonzero), then name (0–255 bytes). A repeat updates the name. |
| 3 SITE | SDK → viewer | `u16 site_id` (nonzero), `u32 line`, `u16 name_length`, then name and remaining file path (up to 255 and 1,024 bytes respectively). |
| 4 EVENTS | SDK → viewer | `u32 thread_id`, then one or more 16-byte records. |
| 5 DROPS | SDK → viewer | `u32 thread_id` and `u64 dropped_delta`. Zero thread ID means a process-wide drop notification. |
| 6 CAPTURE | Viewer → SDK | One byte: 0 stop, 1 start. |

Event record: bytes 0–7 `u64 tick`; 8–11 `u32 value_bits`; 12–13 `u16 site_id`; 14 `u8 kind`; 15 reserved (zero). Kinds: **1** begin, **2** end, **3** frame boundary, **4** counter, **5** marker, **6** measured GPU frame duration (extension). The site is required for begin/counter/marker/GPU frame; use zero for end and frame. Kind 4 interprets the value as signed two’s complement. Kind 6 interprets it as unsigned nanoseconds in 1–4,294,967,295; the CPU tick is when the renderer observes the result, not a GPU execution timestamp. Other kinds do not use the value. Clocks are monotonic and session-relative durations use tick differences, not wall time. Events from different threads may arrive out of order; per-thread ordering is maintained.

HELLO is the first packet from the SDK in every connection. The collector emits thread/site definitions before corresponding records and replays needed definitions after reconnect; IDs are scoped to the session. A viewer starts with capture enabled. The control affects future SDK recording asynchronously; there is no acknowledgment or exact stream cut. The viewer clears unfinished zones on a toggle and suppresses event history while paused. In-flight data around a rapid stop/start may be clipped. Drops and connection boundaries invalidate open zone pairing rather than yielding synthetic durations. Length, kind and declaration errors can terminate the connection; reconnect provides a fresh viewer model. Label bytes are intended to be UTF-8 and have no terminator.

GPU samples are an opt-in extension to v1. A pre-GPU viewer can still read unchanged CPU-only traffic, but will reject kind 6; update the viewer before enabling GPU instrumentation. A GPU-capable viewer accepts both old CPU-only SDKs and SDKs that emit the extension.
