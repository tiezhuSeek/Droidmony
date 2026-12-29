// A presentation sync_file backed by Android Vulkan timeline semaphore + SYNC_FD fence.
// The exported fence payload stays unsignalled until the host confirms Android released the previous frame.
#pragma once
#include <vulkan/vulkan.h>
#include <unistd.h>
#include <stdint.h>

struct DisplayTimeline {
    VkInstance instance{};
    VkDevice device{};
    VkQueue queue{};
    VkSemaphore gate{};
    VkFence fence[16]{};
    uint64_t submitted = 0, done = 0;
    PFN_vkGetFenceFdKHR exportFd = nullptr;
    bool init() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Droidmony display";
        app.apiVersion = VK_API_VERSION_1_2;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ic.pApplicationInfo = &app;
        if (vkCreateInstance(&ic, nullptr, &instance)) return false;
        VkPhysicalDevice gpu{};
        uint32_t n = 1;
        if (vkEnumeratePhysicalDevices(instance, &n, &gpu) < 0 || !n) return false;
        VkPhysicalDeviceExternalFenceInfo fi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_FENCE_INFO};
        fi.handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
        VkExternalFenceProperties props{VK_STRUCTURE_TYPE_EXTERNAL_FENCE_PROPERTIES};
        vkGetPhysicalDeviceExternalFenceProperties(gpu, &fi, &props);
        if (!(props.externalFenceFeatures & VK_EXTERNAL_FENCE_FEATURE_EXPORTABLE_BIT)) return false;
        VkPhysicalDeviceTimelineSemaphoreFeatures feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &feature};
        vkGetPhysicalDeviceFeatures2(gpu, &features);
        if (!feature.timelineSemaphore) return false;
        float priority = 1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueCount = 1; qi.pQueuePriorities = &priority;
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &feature};
        const char* ext = VK_KHR_EXTERNAL_FENCE_FD_EXTENSION_NAME;
        dc.enabledExtensionCount = 1; dc.ppEnabledExtensionNames = &ext;
        dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &qi;
        if (vkCreateDevice(gpu, &dc, nullptr, &device)) return false;
        vkGetDeviceQueue(device, 0, 0, &queue);
        exportFd = (PFN_vkGetFenceFdKHR)vkGetDeviceProcAddr(device, "vkGetFenceFdKHR");
        if (!exportFd || !queue) return false;
        VkSemaphoreTypeCreateInfo timeline{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        timeline.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo sc{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &timeline};
        if (vkCreateSemaphore(device, &sc, nullptr, &gate)) return false;
        VkExportFenceCreateInfo ef{VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO};
        ef.handleTypes = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, &ef};
        for (auto& f : fence) if (vkCreateFence(device, &fc, nullptr, &f)) return false;
        return true;
    }
    int pending(uint64_t seq) {
        if (!gate || seq <= submitted || seq - done > 16) return -1;
        VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        timeline.waitSemaphoreValueCount = 1; timeline.pWaitSemaphoreValues = &seq;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO, &timeline};
        sub.waitSemaphoreCount = 1; sub.pWaitSemaphores = &gate; sub.pWaitDstStageMask = &stage;
        auto f = fence[seq % 16];
        if (vkQueueSubmit(queue, 1, &sub, f)) return -1;
        submitted = seq;
        VkFenceGetFdInfoKHR fd{VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR};
        fd.fence = f; fd.handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
        int out = -1;
        if (exportFd(device, &fd, &out) != VK_SUCCESS) return -1;
        return out;
    }
    bool signal(uint64_t seq) {
        if (!gate || seq <= done) return false;
        VkSemaphoreSignalInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
        si.semaphore = gate; si.value = seq;
        if (vkSignalSemaphore(device, &si)) return false;
        done = seq; return true;
    }
    void closeDevice() {
        if (device) {
            if (submitted > done) signal(submitted);
            vkDeviceWaitIdle(device);
            for (auto f : fence) if (f) vkDestroyFence(device, f, nullptr);
            if (gate) vkDestroySemaphore(device, gate, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }
};
