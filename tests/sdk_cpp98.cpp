/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#define FRAMESCOPE_IMPLEMENTATION
#include "framescope.h"
static int exercise() {
    FS_SCOPE("outer");
    FS_BEGIN("inner");
    FS_COUNTER("widgets", -7);
    FS_MARKER("tick");
    FS_END();
    FS_FRAME();
    return 5;
}
#ifdef FS_TEST_MIXED_ABI
extern "C" int frame_scope_c_abi(void);
#endif
int main() {
#ifdef FS_TEST_MIXED_ABI
    if (!frame_scope_c_abi()) return 1;
#endif
    FS_THREAD("test");
    return exercise() == 5 ? 0 : 1;
}
