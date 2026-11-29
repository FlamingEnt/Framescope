/* SPDX-License-Identifier: Apache-2.0 */
#define FRAMESCOPE_DISABLED
#include "framescope.h"
int main(void) {
    int side = 0;
    FS_THREAD((++side, "thread"));
    FS_BEGIN((++side, "begin"));
    FS_END();
#ifdef __cplusplus
    FS_SCOPE((++side, "scope"));
    { ++side; }
#else
    FS_SCOPE((++side, "scope")) { ++side; }
#endif
    FS_FRAME();
    FS_COUNTER((++side, "counter"), ++side);
    FS_GPU_FRAME((++side, "GPU"), ++side);
    FS_MARKER((++side, "marker"));
    if (!fs_start((++side, "127.0.0.1"), (++side, 4711), (++side, "test"))) return 1;
    fs_stop();
    return side != 1;
}
