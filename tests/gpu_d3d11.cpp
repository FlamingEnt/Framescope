/* SPDX-License-Identifier: Apache-2.0 */
#include "framescope_gpu_d3d11.h"
int main() {
    framescope::D3D11FrameTimer timer;
    if (timer.ready()) return 1;
    if (timer.init(nullptr) || timer.begin_frame() || timer.end_frame()) return 2;
    timer.poll();
    return 0;
}
