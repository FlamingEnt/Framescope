/* SPDX-License-Identifier: Apache-2.0 */
/* Real loader/ICD smoke test. Exits 77 if no supported device is installed. */
#include "framescope_gpu_vulkan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%d: %s\n", __LINE__, #test); exit(1); } } while (0)
#define VK_CHECK(call) do { VkResult check_result = (call); if (check_result != VK_SUCCESS) { \
    fprintf(stderr, "%d: %s returned %d\n", __LINE__, #call, (int)check_result); exit(1); } } while (0)

static unsigned samples;
static uint64_t last_ns;

void fs_gpu_frame(fs_site *site, const char *name, uint64_t duration_ns) {
    CHECK(site && strcmp(name, "Vulkan") == 0 && duration_ns <= UINT32_MAX);
    ++samples;
    last_ns = duration_ns;
}

static VkPhysicalDevice choose_device(VkInstance instance, uint32_t *family_id,
                                      VkQueueFamilyProperties *selected) {
    uint32_t count = 0, i;
    VkPhysicalDevice found = VK_NULL_HANDLE;
    VkPhysicalDevice *devices;
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, NULL));
    if (!count) return found;
    devices = (VkPhysicalDevice *)calloc(count, sizeof(*devices));
    CHECK(devices);
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, devices));
    for (i = 0; i < count && !found; ++i) {
        uint32_t n = 0, j;
        VkQueueFamilyProperties *families;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &n, NULL);
        if (!n) continue;
        families = (VkQueueFamilyProperties *)calloc(n, sizeof(*families));
        CHECK(families);
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &n, families);
        for (j = 0; j < n; ++j) {
            if (!(families[j].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ||
                families[j].timestampValidBits < 36 || families[j].timestampValidBits > 64)
                continue;
            *family_id = j;
            *selected = families[j];
            found = devices[i];
            break;
        }
        free(families);
    }
    free(devices);
    return found;
}

int main(void) {
    VkApplicationInfo app = {0};
    VkInstanceCreateInfo ic = {0};
    VkDeviceQueueCreateInfo qi = {0};
    VkDeviceCreateInfo di = {0};
    VkCommandPoolCreateInfo pci = {0};
    VkCommandBufferAllocateInfo ai = {0};
    VkFenceCreateInfo fi = {0};
    VkBufferCreateInfo bi = {0};
    VkMemoryAllocateInfo mi = {0};
    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceMemoryProperties memory_properties;
    VkQueueFamilyProperties family;
    VkMemoryRequirements requirements;
    VkInstance instance;
    VkDevice device;
    VkPhysicalDevice physical;
    VkQueue queue;
    VkCommandPool pool;
    VkCommandBuffer command;
    VkFence fence;
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkResult result;
    uint32_t family_id = 0, i;
    float priority = 1.0f;
    uint64_t seen = 0;
    fs_vk_frame_timer timer = {0};

    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "FrameScope runtime smoke";
    app.apiVersion = VK_API_VERSION_1_0;
    ic.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ic.pApplicationInfo = &app;
    result = vkCreateInstance(&ic, NULL, &instance);
    if (result == VK_ERROR_INCOMPATIBLE_DRIVER) {
        puts("SKIP: no Vulkan ICD supports the requested API");
        return 77;
    }
    CHECK(result == VK_SUCCESS);
    physical = choose_device(instance, &family_id, &family);
    if (!physical) {
        vkDestroyInstance(instance, NULL);
        puts("SKIP: no timestamp-capable Vulkan graphics/compute queue");
        return 77;
    }
    vkGetPhysicalDeviceProperties(physical, &properties);

    qi.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qi.queueFamilyIndex = family_id;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    di.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    VK_CHECK(vkCreateDevice(physical, &di, NULL, &device));
    vkGetDeviceQueue(device, family_id, 0, &queue);

    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = family_id;
    VK_CHECK(vkCreateCommandPool(device, &pci, NULL, &pool));
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(device, &ai, &command));
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VK_CHECK(vkCreateFence(device, &fi, NULL, &fence));

    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = 4096;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(device, &bi, NULL, &buffer));
    vkGetBufferMemoryRequirements(device, buffer, &requirements);
    vkGetPhysicalDeviceMemoryProperties(physical, &memory_properties);
    for (i = 0; i < memory_properties.memoryTypeCount; ++i)
        if (requirements.memoryTypeBits & (UINT32_C(1) << i)) break;
    CHECK(i < memory_properties.memoryTypeCount);
    mi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mi.allocationSize = requirements.size;
    mi.memoryTypeIndex = i;
    VK_CHECK(vkAllocateMemory(device, &mi, NULL, &memory));
    VK_CHECK(vkBindBufferMemory(device, buffer, memory, 0));

    VK_CHECK(fs_vk_init(&timer, device, &properties, &family, 1));
    for (i = 0; i < 3; ++i) {
        VkCommandBufferBeginInfo begin = {0};
        VkSubmitInfo submit = {0};
        uint64_t token, ns = 0;
        fs_vk_poll_result polled;
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_CHECK(vkBeginCommandBuffer(command, &begin));
        token = fs_vk_begin_frame(&timer, command);
        CHECK(token > seen);
        seen = token;
        vkCmdFillBuffer(command, buffer, 0, bi.size, UINT32_C(0x46ac1234) + i);
        CHECK(fs_vk_end_frame(&timer, token, command));
        VK_CHECK(vkEndCommandBuffer(command));
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        VK_CHECK(vkQueueSubmit(queue, 1, &submit, fence));
        CHECK(fs_vk_mark_submitted(&timer, token, fence));

        polled = fs_vk_poll_frame(&timer, token, &ns);
        if (polled == FS_VK_POLL_PENDING) {
            /* The test harness, not the adapter, bounds the wait. */
            VK_CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_C(5000000000)));
            polled = fs_vk_poll_frame(&timer, token, &ns);
        }
        CHECK(polled == FS_VK_POLL_SAMPLE && samples == i + 1 && ns == last_ns);
        VK_CHECK(vkResetCommandBuffer(command, 0));
        VK_CHECK(vkResetFences(device, 1, &fence));
    }
    {
        VkCommandBufferBeginInfo begin = {0};
        uint64_t token;
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        VK_CHECK(vkBeginCommandBuffer(command, &begin));
        token = fs_vk_begin_frame(&timer, command);
        CHECK(token && !fs_vk_destroy(&timer));
        VK_CHECK(vkEndCommandBuffer(command));
        VK_CHECK(vkResetCommandBuffer(command, 0)); /* discard, never submitted */
        CHECK(fs_vk_abandon_frame(&timer, token));
    }
    CHECK(fs_vk_destroy(&timer));
    vkDestroyBuffer(device, buffer, NULL);
    vkFreeMemory(device, memory, NULL);
    vkDestroyFence(device, fence, NULL);
    vkDestroyCommandPool(device, pool, NULL);
    vkDestroyDevice(device, NULL);
    vkDestroyInstance(instance, NULL);
    printf("Vulkan runtime: %u samples on %s; last duration %llu ns\n",
           samples, properties.deviceName, (unsigned long long)last_ns);
    return 0;
}
