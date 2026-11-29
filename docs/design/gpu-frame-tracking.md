# GPU frame tracking

The first GPU milestone measures elapsed device work per frame. The renderer explicitly brackets its own commands; FrameScope never hooks a graphics API, guesses swap-chain boundaries, or blocks a frame waiting for a query. CPU frame boundaries remain separate.

## Delivery order

1. Test the end-to-end SDK event, viewer buffering, and history plot. Keep the 16-byte event and don't introduce a graphics header or library into the C99 SDK.
2. Add opt-in adapters for D3D9, D3D10, D3D11, D3D12, OpenGL, Vulkan, and Metal. Each adapter owns only a bounded number of in-flight records, and each test must distinguish a pending query from a valid result.
3. Compile the optional integrations where the relevant SDKs are available, run headless and desktop regressions, and report graphics runtime coverage separately from build coverage.

## Clock and capture contract

The GPU duration is measured on the device; the sample's x position is CPU observation time, not the GPU execution start or a correlated CPU frame ID. Multiple queues are independent. Do not sum concurrent intervals or interpret this graph as a calibrated CPU/GPU timeline. Skipped/saturated/unavailable GPU queries do not yield zero-duration stand-ins. Capture is best effort at publication time: a result resolved after a pause or reconnect is shown only if capture is enabled when it is published, and the measured work can predate that capture.
