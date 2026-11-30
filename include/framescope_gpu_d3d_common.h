/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMESCOPE_GPU_D3D_COMMON_H
#define FRAMESCOPE_GPU_D3D_COMMON_H
#include "framescope.h"
#include <cstdint>
namespace framescope {
namespace d3d_detail {
template<class T> inline void release(T*& p) noexcept {
    if (p) { p->Release(); p = nullptr; }
}
inline std::uint64_t duration_ns(std::uint64_t begin, std::uint64_t end,
                                 std::uint64_t frequency) noexcept {
    if (!frequency || end <= begin) return 0;
    const double ns = static_cast<double>(end - begin) * 1000000000.0 /
                      static_cast<double>(frequency);
    return ns >= 1.0 && ns <= 4294967295.0 ? static_cast<std::uint64_t>(ns) : 0;
}
}
}
#endif
