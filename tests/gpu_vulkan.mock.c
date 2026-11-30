/* SPDX-License-Identifier: Apache-2.0 */
#include "framescope_gpu_vulkan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%d: %s\n", __LINE__, #test); exit(1); } } while (0)
#define DEVICE ((VkDevice)(uintptr_t)1)
#define CMD ((VkCommandBuffer)(uintptr_t)2)
#define POOL ((VkQueryPool)(uintptr_t)3)
#define FENCE ((VkFence)(uintptr_t)4)
#define OTHER_CMD ((VkCommandBuffer)(uintptr_t)5)
#define OTHER_FENCE ((VkFence)(uintptr_t)6)

#ifndef FRAMESCOPE_DISABLED
static unsigned created, destroyed, reads, emitted;
static uint64_t last_ns, stamps[2];
static uint32_t reset_index, written[16], writes;
static VkResult fence_status = VK_NOT_READY, query_status = VK_SUCCESS, create_status = VK_SUCCESS;

VKAPI_ATTR VkResult VKAPI_CALL vkCreateQueryPool(VkDevice d, const VkQueryPoolCreateInfo *desc,
                                                 const VkAllocationCallbacks *alloc, VkQueryPool *pool) {
    CHECK(d == DEVICE && !alloc);
    CHECK(desc->sType == VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO && !desc->pNext && !desc->flags);
    CHECK(desc->queryType == VK_QUERY_TYPE_TIMESTAMP && desc->queryCount == 4);
    ++created;
    if (create_status == VK_SUCCESS) *pool = POOL;
    return create_status;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyQueryPool(VkDevice d, VkQueryPool pool,
                                               const VkAllocationCallbacks *alloc) {
    CHECK(d == DEVICE && pool == POOL && !alloc);
    ++destroyed;
}
VKAPI_ATTR void VKAPI_CALL vkCmdResetQueryPool(VkCommandBuffer cmd, VkQueryPool pool, uint32_t first, uint32_t n) {
    CHECK(cmd == CMD && pool == POOL && (first == 0 || first == 2) && n == 2);
    reset_index = first;
}
VKAPI_ATTR void VKAPI_CALL vkCmdWriteTimestamp(VkCommandBuffer cmd, VkPipelineStageFlagBits stage,
                                               VkQueryPool pool, uint32_t query) {
    CHECK(cmd == CMD && pool == POOL);
    if (stage == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT)
        CHECK(query == reset_index);
    else
        CHECK(stage == VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT && (query == 1 || query == 3));
    CHECK(writes < sizeof(written) / sizeof(written[0]));
    written[writes++] = query;
}
VKAPI_ATTR VkResult VKAPI_CALL vkGetFenceStatus(VkDevice d, VkFence fence) {
    CHECK(d == DEVICE && (fence == FENCE || fence == OTHER_FENCE));
    return fence_status;
}
VKAPI_ATTR VkResult VKAPI_CALL vkGetQueryPoolResults(VkDevice d, VkQueryPool pool, uint32_t first,
                                                   uint32_t n, size_t size, void *data, VkDeviceSize stride,
                                                   VkQueryResultFlags flags) {
    CHECK(d == DEVICE && pool == POOL && n == 2 && (first == 0 || first == 2));
    CHECK(size == sizeof(stamps) && stride == sizeof(stamps[0]));
    CHECK(flags == VK_QUERY_RESULT_64_BIT); /* no WAIT even after signaling */
    CHECK(fence_status == VK_SUCCESS);
    ++reads;
    if (query_status == VK_SUCCESS) memcpy(data, stamps, size);
    return query_status;
}
void fs_gpu_frame(fs_site *site, const char *name, uint64_t duration_ns) {
    CHECK(site && strcmp(name, "Vulkan") == 0);
    ++emitted;
    last_ns = duration_ns;
}

int main(void) {
    fs_vk_frame_timer timer = {0};
    VkPhysicalDeviceProperties props = {0};
    VkQueueFamilyProperties queue = {0};
    uint64_t a, b, c, ns = 0;
    const uint64_t wrap36 = UINT64_C(1) << 36;
    props.limits.timestampPeriod = 2.5f;
    queue.queueFlags = VK_QUEUE_GRAPHICS_BIT;
    CHECK(fs_vk_init(&timer, DEVICE, &props, &queue, 2) == VK_ERROR_FEATURE_NOT_PRESENT);
    CHECK(created == 0);
    queue.timestampValidBits = 36;
    queue.queueFlags = VK_QUEUE_TRANSFER_BIT;
    CHECK(fs_vk_init(&timer, DEVICE, &props, &queue, 2) == VK_ERROR_FEATURE_NOT_PRESENT);
    CHECK(created == 0);
    queue.queueFlags = VK_QUEUE_GRAPHICS_BIT;
    create_status = VK_ERROR_OUT_OF_HOST_MEMORY;
    CHECK(fs_vk_init(&timer, DEVICE, &props, &queue, 2) == create_status);
    CHECK(fs_vk_begin_frame(&timer, CMD) == 0);
    create_status = VK_SUCCESS;
    CHECK(fs_vk_init(&timer, DEVICE, &props, &queue, 2) == VK_SUCCESS);
    CHECK(created == 2);
    a = fs_vk_begin_frame(&timer, CMD);
    b = fs_vk_begin_frame(&timer, CMD);
    CHECK(a && b && a != b);
    CHECK(fs_vk_begin_frame(&timer, CMD) == 0 && writes == 2);
    CHECK(written[0] == 0 && written[1] == 2);
    CHECK(!fs_vk_mark_submitted(&timer, a, FENCE));
    CHECK(!fs_vk_end_frame(&timer, a, OTHER_CMD));
    CHECK(fs_vk_end_frame(&timer, a, CMD));
    CHECK(!fs_vk_end_frame(&timer, a, CMD));
    CHECK(writes == 3 && written[2] == 1);
    CHECK(fs_vk_poll_frame(&timer, a, &ns) == FS_VK_POLL_INVALID);
    CHECK(fs_vk_mark_submitted(&timer, a, FENCE));
    CHECK(!fs_vk_destroy(&timer));
    CHECK(fs_vk_poll_frame(&timer, a, &ns) == FS_VK_POLL_PENDING && reads == 0 && !emitted);
    fence_status = VK_ERROR_DEVICE_LOST;
    CHECK(fs_vk_poll_frame(&timer, a, &ns) == FS_VK_POLL_FENCE_ERROR && reads == 0 && !emitted);
    CHECK(fs_vk_begin_frame(&timer, CMD) == 0);
    fence_status = VK_SUCCESS;
    stamps[0] = wrap36 - 2; stamps[1] = 3;
    CHECK(fs_vk_poll_frame(&timer, a, &ns) == FS_VK_POLL_SAMPLE);
    CHECK(ns == 13 && emitted == 1 && last_ns == 13 && reads == 1);
    CHECK(fs_vk_poll_frame(&timer, a, &ns) == FS_VK_POLL_INVALID);
    c = fs_vk_begin_frame(&timer, CMD);
    CHECK(c && c != a && c != b && reset_index == 0);
    CHECK(!fs_vk_abandon_frame(&timer, a));
    CHECK(fs_vk_end_frame(&timer, c, CMD));
    CHECK(fs_vk_mark_submitted(&timer, c, OTHER_FENCE));
    stamps[0] = 1; stamps[1] = UINT64_C(10000000000);
    CHECK(fs_vk_poll_frame(&timer, c, &ns) == FS_VK_POLL_DROPPED && emitted == 1);
    CHECK(fs_vk_end_frame(&timer, b, CMD));
    CHECK(fs_vk_mark_submitted(&timer, b, FENCE));
    query_status = VK_NOT_READY;
    CHECK(fs_vk_poll_frame(&timer, b, &ns) == FS_VK_POLL_DROPPED && emitted == 1);
    CHECK(fs_vk_destroy(&timer) && destroyed == 1);

    queue.timestampValidBits = 64;
    props.limits.timestampPeriod = 1.0f;
    CHECK(fs_vk_init(&timer, DEVICE, &props, &queue, 2) == VK_SUCCESS);
    c = fs_vk_begin_frame(&timer, CMD);
    CHECK(c && c != a && c != b);
    CHECK(fs_vk_end_frame(&timer, c, CMD));
    CHECK(fs_vk_mark_submitted(&timer, c, FENCE));
    query_status = VK_SUCCESS;
    stamps[0] = UINT64_MAX - 3; stamps[1] = 2;
    CHECK(fs_vk_poll_frame(&timer, c, &ns) == FS_VK_POLL_SAMPLE && ns == 6);
    CHECK(emitted == 2);
    c = fs_vk_begin_frame(&timer, CMD);
    CHECK(c && fs_vk_end_frame(&timer, c, CMD));
    CHECK(fs_vk_mark_submitted(&timer, c, FENCE));
    stamps[0] = stamps[1] = 5;
    CHECK(fs_vk_poll_frame(&timer, c, &ns) == FS_VK_POLL_DROPPED);
    CHECK(emitted == 2 && ns == 6);
    c = fs_vk_begin_frame(&timer, CMD);
    CHECK(c && fs_vk_abandon_frame(&timer, c)); /* discarded CB, no submission */
    CHECK(fs_vk_destroy(&timer) && destroyed == 2);
    return 0;
}
#else
int main(void) {
    fs_vk_frame_timer timer = {0};
    VkPhysicalDeviceProperties props = {0};
    VkQueueFamilyProperties queue = {0};
    props.limits.timestampPeriod = 1.0f;
    queue.queueFlags = VK_QUEUE_GRAPHICS_BIT;
    queue.timestampValidBits = 64;
    CHECK(fs_vk_init(&timer, DEVICE, &props, &queue, 2) == VK_ERROR_FEATURE_NOT_PRESENT);
    CHECK(fs_vk_begin_frame(&timer, CMD) == 0);
    CHECK(fs_vk_destroy(&timer));
    return 0;
}
#endif
