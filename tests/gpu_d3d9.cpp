/* SPDX-License-Identifier: Apache-2.0 */
#include "framescope_gpu_d3d9.h"
int main() {
    framescope::D3D9FrameTimer timer;
    if (timer.ready()) return 1;
    if (timer.init(nullptr) || timer.begin_frame() || timer.end_frame()) return 2;
    timer.poll();
    using framescope::d3d_detail::duration_ns;
    if (duration_ns(200, 300, 1000000) != 100000 ||
        duration_ns(200, 199, 1000000) != 0 ||
        duration_ns(200, 300, 0) != 0 ||
        duration_ns(0, 5, 1) != 0) return 3;
    return 0;
}
