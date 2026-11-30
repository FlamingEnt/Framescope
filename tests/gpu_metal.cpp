/* SPDX-License-Identifier: Apache-2.0 */
#include "framescope_gpu_metal.h"

#include <chrono>
#include <iostream>
#include <limits>
#include <thread>
#include <vector>

#define CHECK(condition) do { if (!(condition)) { std::cerr << #condition << "\n"; return 1; } } while (0)

int main() {
    using namespace framescope::metal_detail;
    CHECK(duration_ns(2.0, 2.001) == 1000000);
    CHECK(duration_ns(1.0, 1.0 + 0.0000000006) == 1);
    CHECK(duration_ns(1.0, 1.0 + 0.0000000003) == 0);
    CHECK(duration_ns(1.0, 1.0 + 4.294967295) == UINT32_MAX);
    CHECK(duration_ns(1.0, 6.0) == 0);
    CHECK(duration_ns(0.0, 2.0) == 0);
    CHECK(duration_ns(2.0, 1.0) == 0);
    CHECK(duration_ns(2.0, 2.0) == 0);
    CHECK(duration_ns(1.0, std::numeric_limits<double>::infinity()) == 0);
    CHECK(duration_ns(std::numeric_limits<double>::quiet_NaN(), 2.0) == 0);

    Samples samples(2);
    auto completed = samples.reserve();
    auto abandoned = samples.reserve();
    CHECK(completed && abandoned && !samples.reserve());
    std::vector<uint32_t> seen;
    auto emit = [&](uint32_t ns) { seen.push_back(ns); };
    samples.poll(emit);
    CHECK(seen.empty() && !samples.reserve());
    abandoned.reset();
    samples.poll(emit);
    CHECK(seen.empty());
    auto spare = samples.reserve();
    CHECK(spare && !samples.reserve());
    std::thread driver([completed] { completed->finish(1700); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        samples.poll(emit);
        if (!seen.empty()) break;
        std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < deadline);
    driver.join();
    samples.poll(emit);
    CHECK(seen.size() == 1 && seen[0] == 1700);
    auto reused = samples.reserve();
    CHECK(reused && !samples.reserve());
    completed.reset(); // an old callback block being discarded must not free the reused slot
    samples.poll(emit);
    CHECK(!samples.reserve());
    spare->finish(0); // unsuccessful command buffer
    reused->finish(2890);
    samples.poll(emit);
    CHECK(seen.size() == 2 && seen[1] == 2890);
    samples.poll(emit);
    CHECK(seen.size() == 2);

    std::shared_ptr<Ticket> late;
    {
        Samples dying(1);
        late = dying.reserve();
        CHECK(late);
    }
    late->finish(21);
    late.reset();
    return 0;
}
