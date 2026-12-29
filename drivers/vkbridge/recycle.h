// The system renderer repeatedly rebuilds the same immutable objects.
// Only lend out an object after the client has explicitly destroyed it.
#pragma once
#include <vulkan/vulkan.h>
#include <stdint.h>
#include <string.h>

template<unsigned Capacity> struct RenderPool {
    struct View {
        VkImageViewCreateInfo key;
        VkImageView handle;
        bool free;
    };
    struct Frame {
        VkRenderPass renderPass;
        uint32_t width, height, layers, count;
        VkImageView attachments[4];
        VkFramebuffer handle;
        bool free;
    };
    VkDevice device = VK_NULL_HANDLE;
    View views[Capacity]{};
    Frame frames[Capacity]{};

    static bool plain(const VkImageViewCreateInfo& info) { return !info.pNext; }
    static bool plain(const VkFramebufferCreateInfo& info) {
        return !info.pNext && !info.flags && info.attachmentCount <= 4 &&
               (!info.attachmentCount || info.pAttachments);
    }
    static bool same(const VkImageViewCreateInfo& a, const VkImageViewCreateInfo& b) {
        return a.flags == b.flags && a.image == b.image && a.viewType == b.viewType &&
               a.format == b.format && !memcmp(&a.components, &b.components, sizeof a.components) &&
               !memcmp(&a.subresourceRange, &b.subresourceRange, sizeof a.subresourceRange);
    }
    static Frame makeKey(const VkFramebufferCreateInfo& info) {
        Frame f{};
        f.renderPass = info.renderPass; f.width = info.width; f.height = info.height;
        f.layers = info.layers; f.count = info.attachmentCount;
        for (uint32_t i = 0; i < f.count; i++) f.attachments[i] = info.pAttachments[i];
        return f;
    }
    static bool same(const Frame& a, const Frame& b) {
        return a.renderPass == b.renderPass && a.width == b.width && a.height == b.height &&
               a.layers == b.layers && a.count == b.count &&
               !memcmp(a.attachments, b.attachments, a.count * sizeof(VkImageView));
    }
    bool lend(View* entries, const VkImageViewCreateInfo& info, VkImageView* out) {
        for (unsigned i = 0; i < Capacity; i++)
            if (entries[i].handle && entries[i].free && same(entries[i].key, info)) {
                entries[i].free = false; *out = entries[i].handle; return true;
            }
        return false;
    }
    bool lend(Frame* entries, const VkFramebufferCreateInfo& info, VkFramebuffer* out) {
        auto key = makeKey(info);
        for (unsigned i = 0; i < Capacity; i++)
            if (entries[i].handle && entries[i].free && same(entries[i], key)) {
                entries[i].free = false; *out = entries[i].handle; return true;
            }
        return false;
    }
    template<class T, class H> bool retire(T* entries, H handle) {
        for (unsigned i = 0; i < Capacity; i++)
            if (entries[i].handle == handle) { entries[i].free = true; return true; }
        return false;
    }
    template<class Out> void add(Out& out, const VkImageViewCreateInfo& info, VkImageView handle) {
        unsigned slot = Capacity;
        for (unsigned i = 0; i < Capacity; i++) {
            if (!views[i].handle) { slot = i; break; }
            if (views[i].free && slot == Capacity) slot = i;
        }
        if (slot == Capacity) return;
        if (views[slot].handle) {
            auto old = views[slot].handle;
            views[slot] = {};
            removeView(out, old);
            out.view(device, old);
        }
        views[slot] = {info, handle, false};
    }
    template<class Out> void add(Out& out, const VkFramebufferCreateInfo& info, VkFramebuffer handle) {
        unsigned slot = Capacity;
        for (unsigned i = 0; i < Capacity; i++) {
            if (!frames[i].handle) { slot = i; break; }
            if (frames[i].free && slot == Capacity) slot = i;
        }
        if (slot == Capacity) return;
        if (frames[slot].handle) out.frame(device, frames[slot].handle);
        frames[slot] = makeKey(info);
        frames[slot].handle = handle;
        frames[slot].free = false;
    }
    template<class Out> void removeView(Out& out, VkImageView view) {
        for (unsigned i = 0; i < Capacity; i++) if (frames[i].handle) {
            bool hit = false;
            for (uint32_t j = 0; j < frames[i].count; j++) hit |= frames[i].attachments[j] == view;
            if (hit) { auto f = frames[i].handle; bool dead = frames[i].free; frames[i] = {}; if (dead) out.frame(device, f); }
        }
    }
    template<class Out> void removeImage(Out& out, VkImage image) {
        for (unsigned i = 0; i < Capacity; i++) if (views[i].handle && views[i].key.image == image) {
            auto v = views[i].handle; bool dead = views[i].free; views[i] = {};
            removeView(out, v);
            if (dead) out.view(device, v);
        }
    }
    template<class Out> void removePass(Out& out, VkRenderPass pass) {
        for (unsigned i = 0; i < Capacity; i++) if (frames[i].handle && frames[i].renderPass == pass) {
            auto f = frames[i].handle; bool dead = frames[i].free; frames[i] = {};
            if (dead) out.frame(device, f);
        }
    }
    template<class Out> void clear(Out& out) {
        for (unsigned i = 0; i < Capacity; i++) {
            if (frames[i].handle && frames[i].free) out.frame(device, frames[i].handle);
            frames[i] = {};
        }
        for (unsigned i = 0; i < Capacity; i++) {
            if (views[i].handle && views[i].free) out.view(device, views[i].handle);
            views[i] = {};
        }
        device = VK_NULL_HANDLE;
    }
};
