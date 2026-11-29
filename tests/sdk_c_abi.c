/* SPDX-License-Identifier: Apache-2.0 */
/* Link a C99 producer T.U. to sdk_cpp98.cpp's C++98 SDK implementation. */
#include "framescope.h"
int frame_scope_c_abi(void) {
    FS_SCOPE("C caller") { FS_FRAME(); }
    FS_THREAD("C caller");
    return 1;
}
