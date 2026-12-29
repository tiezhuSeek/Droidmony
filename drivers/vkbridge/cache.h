// Android Vulkan cache for the container's system compositor.
#pragma once
#include <vulkan/vulkan.h>
#include <zlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <errno.h>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

struct CompositorCache {
    static constexpr size_t limit = 16u << 20;
    static constexpr const char* file = "renderer-v1.bin";
    struct Header { uint32_t magic, driver, size, checksum; };
    std::mutex mutex;
    int dir = -1;
    VkDevice device{};
    VkPipelineCache implicit{}, archive{};
    VkPhysicalDeviceProperties gpu{};
    std::vector<VkPipelineCache> tracked;
    bool dirty = false, started = false;
    unsigned restored = 0;
    uint32_t previousSize = 0, previousSum = 0;

    static bool transfer(int fd, void* data, size_t n, bool writing) {
        auto* p = (unsigned char*)data;
        while (n) {
            ssize_t k = writing ? write(fd, p, n) : read(fd, p, n);
            if (k < 0 && errno == EINTR) continue;
            if (k <= 0) return false;
            n -= k; p += k;
        }
        return true;
    }
    bool compatible(const std::vector<unsigned char>& bytes) const {
        VkPipelineCacheHeaderVersionOne h{};
        if (bytes.size() < sizeof(h)) return false;
        memcpy(&h, bytes.data(), sizeof(h));
        return h.headerSize == sizeof(h) && h.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
               h.vendorID == gpu.vendorID && h.deviceID == gpu.deviceID &&
               !memcmp(h.pipelineCacheUUID, gpu.pipelineCacheUUID, VK_UUID_SIZE);
    }
    void readArchive(std::vector<unsigned char>& bytes) {
        int fd = openat(dir, file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (fd < 0) return;
        struct stat s{};
        Header h{};
        if (!fstat(fd, &s) && S_ISREG(s.st_mode) && s.st_uid == getuid() && s.st_nlink == 1 &&
            transfer(fd, &h, sizeof h, false) && h.magic == 0x50435831 && h.driver == gpu.driverVersion &&
            h.size && h.size <= limit && s.st_size == off_t(sizeof h + h.size)) {
            bytes.resize(h.size);
            if (!transfer(fd, bytes.data(), h.size, false) || !compatible(bytes) ||
                crc32(0, bytes.data(), h.size) != h.checksum) bytes.clear();
        }
        close(fd);
    }
    void writeArchive(std::vector<unsigned char>& bytes, uint32_t driver) {
        char tmp[48];
        snprintf(tmp, sizeof tmp, ".renderer-%d.tmp", getpid());
        Header h{0x50435831, driver, uint32_t(bytes.size()),
                 uint32_t(crc32(0, bytes.data(), bytes.size()))};
        {
            std::lock_guard g(mutex);
            if (previousSize == h.size && previousSum == h.checksum) return;
        }
        int fd = openat(dir, tmp, O_CREAT | O_WRONLY | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) return;
        bool ok = transfer(fd, &h, sizeof h, true) && transfer(fd, bytes.data(), bytes.size(), true);
        if (close(fd) || !ok || renameat(dir, tmp, dir, file)) {
            unlinkat(dir, tmp, 0);
            return;
        }
        {
            std::lock_guard g(mutex);
            previousSize = h.size; previousSum = h.checksum;
        }
    }
    void snapshot() {
        std::vector<unsigned char> bytes;
        uint32_t driver;
        {
            std::lock_guard g(mutex);
            if (!dirty || !device) return;
            if (vkMergePipelineCaches(device, archive, tracked.size(), tracked.data())) return;
            size_t n = 0;
            if (vkGetPipelineCacheData(device, archive, &n, nullptr) || !n || n > limit) return;
            bytes.resize(n);
            if (vkGetPipelineCacheData(device, archive, &n, bytes.data())) return;
            bytes.resize(n);
            if (!compatible(bytes)) return;
            driver = gpu.driverVersion;
            dirty = false;
        }
        writeArchive(bytes, driver);
    }
    static void* writer(void* p) {
        auto* self = (CompositorCache*)p;
        for (;;) { sleep(2); self->snapshot(); }
    }
    void start(VkPhysicalDevice physical, VkDevice d, bool background = true) {
        if (dir < 0) return;
        std::lock_guard g(mutex);
        if (device) return;
        vkGetPhysicalDeviceProperties(physical, &gpu);
        std::vector<unsigned char> initial;
        readArchive(initial);
        VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        ci.initialDataSize = initial.size(); ci.pInitialData = initial.empty() ? nullptr : initial.data();
        if (vkCreatePipelineCache(d, &ci, nullptr, &archive)) {
            ci.initialDataSize = 0; ci.pInitialData = nullptr;
            if (vkCreatePipelineCache(d, &ci, nullptr, &archive)) return;
        }
        if (vkCreatePipelineCache(d, &ci, nullptr, &implicit)) {
            vkDestroyPipelineCache(d, archive, nullptr); archive = nullptr; return;
        }
        restored = ci.initialDataSize;
        previousSize = restored;
        previousSum = restored ? crc32(0, initial.data(), initial.size()) : 0;
        device = d; tracked.push_back(implicit);
        if (background && !started) {
            pthread_t t;
            if (!pthread_create(&t, nullptr, writer, this)) { pthread_detach(t); started = true; }
        }
    }
    void add(VkDevice d, VkPipelineCache c, const VkPipelineCacheCreateInfo& info) {
        if (dir < 0 || !c || info.flags || info.initialDataSize) return;
        std::lock_guard g(mutex);
        if (d != device || tracked.size() >= 64) return;
        if (!vkMergePipelineCaches(d, c, 1, &archive)) tracked.push_back(c);
    }
    void remove(VkDevice d, VkPipelineCache c) {
        if (dir < 0) return;
        std::lock_guard g(mutex);
        if (d != device) return;
        for (size_t j = 1; j < tracked.size(); j++) if (tracked[j] == c) {
            if (!vkMergePipelineCaches(d, archive, 1, &c)) dirty = true;
            tracked[j] = tracked.back(); tracked.pop_back(); break;
        }
    }
    void use(VkDevice d, VkPipelineCache& c) {
        if (dir < 0 || c) return;
        std::lock_guard g(mutex);
        if (device == d) c = implicit;
    }
    void compiled(VkDevice d, VkPipelineCache c) {
        if (dir < 0) return;
        std::lock_guard g(mutex);
        if (device == d && c) dirty = true;
    }
    void stop(VkDevice d) {
        if (dir < 0) return;
        std::lock_guard g(mutex);
        if (!device || device != d) return;
        vkDestroyPipelineCache(d, implicit, nullptr);
        vkDestroyPipelineCache(d, archive, nullptr);
        implicit = archive = nullptr; device = nullptr; dirty = false; tracked.clear();
    }
};
