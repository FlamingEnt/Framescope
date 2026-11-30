/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Optional Vulkan 1.0 GPU frame timing; see docs/design/gpu-vulkan.md.
 * Include only in an instrumented Vulkan application, not in the CPU SDK.
 */
#ifndef FRAMESCOPE_GPU_VULKAN_H_INCLUDED
#define FRAMESCOPE_GPU_VULKAN_H_INCLUDED

#include <float.h>
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "framescope.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { FS_VK_MAX_FRAMES = 16 };

typedef enum fs_vk_poll_result {
    FS_VK_POLL_FENCE_ERROR = -2, /* completion not established; slot still held */
    FS_VK_POLL_INVALID = -1,     /* invalid handle or not marked submitted */
    FS_VK_POLL_PENDING = 0,
    FS_VK_POLL_SAMPLE = 1,      /* complete, slot released, sample offered to SDK */
    FS_VK_POLL_DROPPED = 2      /* complete, slot released, no sample */
} fs_vk_poll_result;

/* Storage only; application code should not modify these fields. A timer is
 * zero-initialized before its first use and must not be copied after init. */
typedef struct fs_vk_slot {
    uint64_t token;
    VkCommandBuffer command;
    VkFence fence;
    unsigned state;
} fs_vk_slot;

typedef struct fs_vk_frame_timer {
    VkDevice device;
    VkQueryPool pool;
    uint32_t capacity;
    uint32_t valid_bits;
    float period_ns;
    uint64_t last_token;
    fs_vk_slot slots[FS_VK_MAX_FRAMES];
} fs_vk_frame_timer;

#ifndef FRAMESCOPE_DISABLED

enum { FS_VK_FREE, FS_VK_RECORDING, FS_VK_RECORDED, FS_VK_SUBMITTED };

static inline void fs_vk_free_slot(fs_vk_slot *slot) {
    slot->state = FS_VK_FREE;
    slot->token = 0;
    slot->command = 0;
    slot->fence = 0;
}

static inline fs_vk_slot *fs_vk_find_slot(fs_vk_frame_timer *timer, uint64_t token) {
    uint32_t i;
    if (!timer || !timer->pool || !token) return 0;
    for (i = 0; i < timer->capacity; ++i)
        if (timer->slots[i].token == token && timer->slots[i].state != FS_VK_FREE)
            return &timer->slots[i];
    return 0;
}

/* The properties must describe this device and the one graphics/compute
 * queue family used for all instrumented frames. */
static inline VkResult fs_vk_init(fs_vk_frame_timer *timer, VkDevice device,
                                  const VkPhysicalDeviceProperties *props,
                                  const VkQueueFamilyProperties *family, uint32_t capacity) {
    VkQueryPool pool = 0;
    VkResult result;
    VkQueryPoolCreateInfo desc = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, 0, 0,
                                  VK_QUERY_TYPE_TIMESTAMP, 0, 0};
    if (!timer || timer->pool || !device || !props || !family ||
        capacity == 0 || capacity > FS_VK_MAX_FRAMES)
        return VK_ERROR_INITIALIZATION_FAILED;
    if (family->timestampValidBits < 36 || family->timestampValidBits > 64 ||
        !(family->queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ||
        !(props->limits.timestampPeriod > 0.0f && props->limits.timestampPeriod <= FLT_MAX))
        return VK_ERROR_FEATURE_NOT_PRESENT;
    desc.queryCount = capacity * 2;
    result = vkCreateQueryPool(device, &desc, 0, &pool);
    if (result != VK_SUCCESS) return result;
    timer->device = device;
    timer->pool = pool;
    timer->capacity = capacity;
    timer->valid_bits = family->timestampValidBits;
    timer->period_ns = props->limits.timestampPeriod;
    return VK_SUCCESS;
}

/* Does not wait. Returns 0 if any commands could still reference its pool. */
static inline int fs_vk_destroy(fs_vk_frame_timer *timer) {
    uint32_t i;
    if (!timer || !timer->pool) return 1;
    for (i = 0; i < timer->capacity; ++i)
        if (timer->slots[i].state != FS_VK_FREE) return 0;
    vkDestroyQueryPool(timer->device, timer->pool, 0);
    timer->pool = 0;
    timer->device = 0;
    timer->capacity = 0;
    return 1;
}

/* Outside a render pass/rendering scope, reserve a free pair and record its
 * reset immediately before its first timestamp. Zero means skip this frame. */
static inline uint64_t fs_vk_begin_frame(fs_vk_frame_timer *timer, VkCommandBuffer command) {
    uint32_t i;
    if (!timer || !timer->pool || !command || timer->last_token == UINT64_MAX) return 0;
    for (i = 0; i < timer->capacity; ++i) {
        fs_vk_slot *slot = &timer->slots[i];
        if (slot->state != FS_VK_FREE) continue;
        slot->token = ++timer->last_token;
        slot->command = command;
        slot->state = FS_VK_RECORDING;
        vkCmdResetQueryPool(command, timer->pool, i * 2, 2);
        vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timer->pool, i * 2);
        return slot->token;
    }
    return 0;
}

/* Record after the measured workload, in the same primary command buffer,
 * outside render passes/rendering scopes. Do not replay the recorded commands. */
static inline int fs_vk_end_frame(fs_vk_frame_timer *timer, uint64_t token, VkCommandBuffer command) {
    fs_vk_slot *slot = fs_vk_find_slot(timer, token);
    if (!slot || slot->state != FS_VK_RECORDING || slot->command != command) return 0;
    vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timer->pool,
                        (uint32_t)(slot - timer->slots) * 2 + 1);
    slot->state = FS_VK_RECORDED;
    return 1;
}

/* Call only after a successful submission of this command buffer using this
 * fence. The application must not reset, destroy or reuse the fence while held. */
static inline int fs_vk_mark_submitted(fs_vk_frame_timer *timer, uint64_t token, VkFence fence) {
    fs_vk_slot *slot = fs_vk_find_slot(timer, token);
    if (!slot || slot->state != FS_VK_RECORDED || !fence) return 0;
    slot->fence = fence;
    slot->state = FS_VK_SUBMITTED;
    return 1;
}

/* Only abandon if the caller has discarded/reset non-submitted command
 * contents without future playback, or externally established completion
 * with no future playback. The adapter cannot verify that precondition. */
static inline int fs_vk_abandon_frame(fs_vk_frame_timer *timer, uint64_t token) {
    fs_vk_slot *slot = fs_vk_find_slot(timer, token);
    if (!slot) return 0;
    fs_vk_free_slot(slot);
    return 1;
}

/* Poll from the CPU/render thread. Do not wait for either the fence or queries. */
static inline fs_vk_poll_result fs_vk_poll_frame(fs_vk_frame_timer *timer, uint64_t token,
                                                uint64_t *duration_ns) {
    fs_vk_slot *slot = fs_vk_find_slot(timer, token);
    uint64_t ticks[2], elapsed, rounded_ns;
    double ns;
    VkResult result;
    if (!slot || slot->state != FS_VK_SUBMITTED) return FS_VK_POLL_INVALID;

    result = vkGetFenceStatus(timer->device, slot->fence);
    if (result == VK_NOT_READY) return FS_VK_POLL_PENDING;
    if (result != VK_SUCCESS) return FS_VK_POLL_FENCE_ERROR;
    /* Query availability alone can be stale from when this pair was last used.
     * Wait for proof that this submission's reset and both writes completed,
     * then use host retrieval without WAIT or PARTIAL. */
    result = vkGetQueryPoolResults(timer->device, timer->pool,
                                  (uint32_t)(slot - timer->slots) * 2, 2, sizeof(ticks),
                                  ticks, sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT);
    fs_vk_free_slot(slot);
    if (result != VK_SUCCESS) return FS_VK_POLL_DROPPED;

    elapsed = ticks[1] - ticks[0]; /* unsigned 64-bit wrap defined by C/C++ */
    if (timer->valid_bits < 64)
        elapsed &= (UINT64_C(1) << timer->valid_bits) - 1;
    ns = (double)elapsed * (double)timer->period_ns;
    /* Round to nearest integer ns, rejecting durations outside the wire range. */
    if (!(ns >= 0.5 && ns < (double)UINT32_MAX + 0.5)) return FS_VK_POLL_DROPPED;
    rounded_ns = (uint64_t)(ns + 0.5);
    if (duration_ns) *duration_ns = rounded_ns;
    FS_GPU_FRAME("Vulkan", rounded_ns);
    return FS_VK_POLL_SAMPLE;
}

#else

/* Keep disabled adapters free of loader symbols and GPU side effects. */
static inline VkResult fs_vk_init(fs_vk_frame_timer *timer, VkDevice device,
                                  const VkPhysicalDeviceProperties *props,
                                  const VkQueueFamilyProperties *family, uint32_t capacity) {
    (void)timer; (void)device; (void)props; (void)family; (void)capacity;
    return VK_ERROR_FEATURE_NOT_PRESENT;
}
static inline int fs_vk_destroy(fs_vk_frame_timer *timer) { (void)timer; return 1; }
static inline uint64_t fs_vk_begin_frame(fs_vk_frame_timer *timer, VkCommandBuffer command) {
    (void)timer; (void)command; return 0;
}
static inline int fs_vk_end_frame(fs_vk_frame_timer *timer, uint64_t token, VkCommandBuffer command) {
    (void)timer; (void)token; (void)command; return 0;
}
static inline int fs_vk_mark_submitted(fs_vk_frame_timer *timer, uint64_t token, VkFence fence) {
    (void)timer; (void)token; (void)fence; return 0;
}
static inline int fs_vk_abandon_frame(fs_vk_frame_timer *timer, uint64_t token) {
    (void)timer; (void)token; return 0;
}
static inline fs_vk_poll_result fs_vk_poll_frame(fs_vk_frame_timer *timer, uint64_t token,
                                                uint64_t *duration_ns) {
    (void)timer; (void)token; (void)duration_ns; return FS_VK_POLL_INVALID;
}

#endif

#ifdef __cplusplus
}
#endif
#endif
