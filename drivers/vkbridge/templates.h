// Expand VkDescriptorUpdateTemplate on the guest side into regular descriptor writes.
struct LocalTemplate {
    VkPipelineBindPoint bind;
    uint32_t count, elements;
    VkDescriptorUpdateTemplateEntry entries[];
};
static VkResult front_vkCreateDescriptorUpdateTemplate(VkDevice,
        const VkDescriptorUpdateTemplateCreateInfo* info, const VkAllocationCallbacks*,
        VkDescriptorUpdateTemplate* out) {
    auto n = info->descriptorUpdateEntryCount;
    if (n > 65536) return VK_ERROR_OUT_OF_HOST_MEMORY;
    size_t len = n * sizeof(VkDescriptorUpdateTemplateEntry);
    auto* t = (LocalTemplate*)malloc(sizeof(LocalTemplate) + len);
    if (!t) return VK_ERROR_OUT_OF_HOST_MEMORY;
    t->bind = info->pipelineBindPoint; t->count = n; t->elements = 0;
    if (n) memcpy(t->entries, info->pDescriptorUpdateEntries, len);
    for (unsigned i = 0; i < n; i++) {
        auto& e = t->entries[i];
        if ((!imageDesc(e.descriptorType) && !bufferDesc(e.descriptorType) && !texelDesc(e.descriptorType))
            || e.descriptorCount > 65536 - t->elements) {
            free(t); return VK_ERROR_FEATURE_NOT_PRESENT;
        }
        t->elements += e.descriptorCount;
    }
    *out = (VkDescriptorUpdateTemplate)t;
    return VK_SUCCESS;
}
static void front_vkDestroyDescriptorUpdateTemplate(VkDevice, VkDescriptorUpdateTemplate t,
                                                     const VkAllocationCallbacks*) { free(t); }
template<class F> static void expand(VkDescriptorUpdateTemplate h, VkDescriptorSet set, const void* data, F send) {
    auto* t = (LocalTemplate*)h;
    auto* w = (VkWriteDescriptorSet*)calloc(t->count, sizeof(VkWriteDescriptorSet));
    auto* b = (uint8_t*)calloc(t->elements, sizeof(VkDescriptorImageInfo) + sizeof(VkDescriptorBufferInfo));
    if (w && b) {
        auto* dst = b;
        for (uint32_t i = 0; i < t->count; i++) {
            auto& e = t->entries[i];
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, e.dstBinding, e.dstArrayElement,
                    e.descriptorCount, e.descriptorType};
            size_t bytes;
            if (imageDesc(e.descriptorType)) {
                w[i].pImageInfo = (VkDescriptorImageInfo*)dst; bytes = sizeof(VkDescriptorImageInfo);
            } else if (bufferDesc(e.descriptorType)) {
                w[i].pBufferInfo = (VkDescriptorBufferInfo*)dst; bytes = sizeof(VkDescriptorBufferInfo);
            } else {
                w[i].pTexelBufferView = (VkBufferView*)dst; bytes = sizeof(VkBufferView);
            }
            for (uint32_t j = 0; j < e.descriptorCount; j++, dst += bytes)
                memcpy(dst, (const uint8_t*)data + e.offset + j * e.stride, bytes);
        }
        send(t->bind, t->count, w);
    }
    free(w); free(b);
}
static void front_vkUpdateDescriptorSetWithTemplate(VkDevice d, VkDescriptorSet s,
                                                     VkDescriptorUpdateTemplate h, const void* data) {
    expand(h, s, data, [&](VkPipelineBindPoint, uint32_t n, const VkWriteDescriptorSet* p) {
        front_vkUpdateDescriptorSets(d, n, p, 0, nullptr);
    });
}
static void front_vkCmdPushDescriptorSetWithTemplate(VkCommandBuffer c, VkDescriptorUpdateTemplate h,
        VkPipelineLayout l, uint32_t set, const void* data) {
    expand(h, VK_NULL_HANDLE, data, [&](VkPipelineBindPoint b, uint32_t n, const VkWriteDescriptorSet* p) {
        front_vkCmdPushDescriptorSet(c, b, l, set, n, p);
    });
}
static void front_vkCmdPushDescriptorSetWithTemplate2(VkCommandBuffer c,
                                                      const VkPushDescriptorSetWithTemplateInfo* info) {
    front_vkCmdPushDescriptorSetWithTemplate(c, info->descriptorUpdateTemplate, info->layout, info->set, info->pData);
}
