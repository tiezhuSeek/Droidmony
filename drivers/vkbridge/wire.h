// Both endpoints are arm64, little-endian. Host and guest compile the same
// Vulkan registry declarations. Only scalar data and fds cross the boundary.
#pragma once
#include <vulkan/vulkan.h>
#include "transport.h"
#include "args.inc"

static_assert(sizeof(void*) == 8 && sizeof(VkImage) == 8);
static constexpr int64_t failed = VK_ERROR_DEVICE_LOST;

struct Cursor {
    uint8_t* base = nullptr;
    size_t pos = 0, limit = capacity;
    bool ok = true;
    unsigned depth = 0;
    static size_t aligned(size_t n) { return (n + 7) & ~size_t(7); }
    void* take(size_t n) {
        if (!ok || n > limit || pos > limit - aligned(n)) { ok = false; return nullptr; }
        auto* p = base + pos; pos += aligned(n); return p;
    }
    static void* pointer(void* field) { void* p; memcpy(&p, field, sizeof p); return p; }
    static void assign(void* field, const void* p) { memcpy(field, &p, sizeof p); }
    static bool more(void* field) { return pointer(field) != nullptr; }
};

static bool imageDesc(VkDescriptorType t) {
    return t == VK_DESCRIPTOR_TYPE_SAMPLER || t == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ||
           t == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || t == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ||
           t == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
}
static bool bufferDesc(VkDescriptorType t) {
    return t == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || t == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
           t == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || t == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
}
static bool texelDesc(VkDescriptorType t) {
    return t == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER || t == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
}
template<class W> static void imageInfo(W& w, VkDescriptorImageInfo& v, VkDescriptorType t) {
    if (t == VK_DESCRIPTOR_TYPE_SAMPLER || t == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
        w.handle(v.sampler, K_Sampler, false);
    else v.sampler = VK_NULL_HANDLE;
    if (t != VK_DESCRIPTOR_TYPE_SAMPLER) w.handle(v.imageView, K_ImageView, false);
    else v.imageView = VK_NULL_HANDLE;
}
