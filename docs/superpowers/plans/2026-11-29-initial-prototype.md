# Initial CPU profiler implementation plan

1. Agree on a stable, versioned wire contract. Pin test fixtures for headers, message shapes and 16-byte records before implementing the collector and reader.
2. Implement the single-header producer and test overflow, FIFO, C99/C++98 integration, and disabled macros. The collector alone handles sockets and registration replay.
3. Implement a bounded nonblocking receiver and session model. Test byte-by-byte input, malformed headers and payloads, reconnect and capture state.
4. Add a deterministic two-connection integration fixture: require valid nested zones, metadata, counters and recovered data from the actual SDK.
5. Add the interactive SDL3/ImGui viewer and demo. Smoke-test an OpenGL context and a connected sample where the host permits it.
6. Document limits, run CTest with exact evidence, configure a three-OS build matrix and open a draft PR from the development branch.
