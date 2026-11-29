/* SPDX-License-Identifier: Apache-2.0 */
#include "framescope_gpu_d3d12.h"
int main() {
    framescope::D3D12FrameTimer timer;
    if (timer.ready()) return 1;
    if (timer.init(nullptr, nullptr) || timer.begin_frame(nullptr) || timer.end_frame(nullptr) || timer.submitted()) return 2;
    timer.poll();
    return 0;
}
