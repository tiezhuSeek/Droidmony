// PowerVR D-Series (DXT-48-1536, Tensor G5) low-level milestone & cross-ABI bridge verification.
// Compiles twice from one source:
//   1. Host Bionic binary (default): tests native PowerVR Vulkan ICD, AHardwareBuffer gralloc stride & import,
//      DRM modifier vs linear tiling matrix, overlapping-triangle DDGR InputAttachment (127/255 FP16 bug & fix),
//      SYNC_FD semaphore export/import, DisplayTimeline (mode 2), and serves /dev/msh_disp to run the musl guest!
//   2. Musl guest binary (-DGUEST_MODE=1): runs inside libmsh.so container runtime, loads vulkan.msh.so ->
//      vulkan.android.so -> AF_UNIX bridge -> Bionic libandroidvk.so -> PowerVR DXT-48-1536, tests VK_OHOS_native_buffer,
//      automatic RelaxedPrecision stripping, 4-layer overlapping-triangle DDGR InputAttachment, and vkQueueSignalReleaseImageOHOS.
#define VK_NO_PROTOTYPES
#if !defined(GUEST_MODE)
#define VK_USE_PLATFORM_ANDROID_KHR
#include <android/hardware_buffer.h>
#endif
#include <vulkan/vulkan.h>
#include <vulkan/vk_icd.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "disp.h"

typedef uint32_t u32;
typedef uint64_t u64;
typedef uint8_t u8;

static int bad = 0;
static bool say(const char* label, bool ok, long code = 0) {
    printf("  %-58s %s", label, ok ? "PASS" : "FAIL");
    if (!ok) printf(" (%ld)", code);
    puts("");
    if (!ok) ++bad;
    return ok;
}

struct HeapAlloc { u64 len; u32 fd, fl; u64 hf; };
static int dma_alloc(size_t n) {
    int h = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
    if (h < 0) return -1;
    HeapAlloc a = {(n + 4095ull) & ~4095ull, 0, O_RDWR | O_CLOEXEC, 0};
    int r = ioctl(h, _IOWR('H', 0, HeapAlloc), &a);
    close(h);
    return r ? -1 : (int)a.fd;
}
static void dma_sync(int fd, bool end) {
    u64 f = 3ull | (end ? 4ull : 0ull);
    ioctl(fd, _IOW('b', 0, u64), &f);
}

// Full-screen triangle repeated per (gl_VertexIndex / 3) layer.
static const u32 sh_vert[] = {
    0x07230203,0x00010000,0x0008000b,0x0000002e,0x00000000,0x00020011,0x00000001,0x0006000b,
    0x00000001,0x4c534c47,0x6474732e,0x3035342e,0x00000000,0x0003000e,0x00000000,0x00000001,
    0x0007000f,0x00000000,0x00000004,0x6e69616d,0x00000000,0x0000000a,0x00000024,0x00030003,
    0x00000002,0x000001c2,0x00040005,0x00000004,0x6e69616d,0x00000000,0x00030005,0x00000008,
    0x00000076,0x00060005,0x0000000a,0x565f6c67,0x65747265,0x646e4978,0x00007865,0x00030005,
    0x00000011,0x00736f70,0x00060005,0x00000022,0x505f6c67,0x65567265,0x78657472,0x00000000,
    0x00060006,0x00000022,0x00000000,0x505f6c67,0x7469736f,0x006e6f69,0x00070006,0x00000022,
    0x00000001,0x505f6c67,0x746e696f,0x657a6953,0x00000000,0x00070006,0x00000022,0x00000002,
    0x435f6c67,0x4470696c,0x61747369,0x0065636e,0x00070006,0x00000022,0x00000003,0x435f6c67,
    0x446c6c75,0x61747369,0x0065636e,0x00030005,0x00000024,0x00000000,0x00040047,0x0000000a,
    0x0000000b,0x0000002a,0x00030047,0x00000022,0x00000002,0x00050048,0x00000022,0x00000000,
    0x0000000b,0x00000000,0x00050048,0x00000022,0x00000001,0x0000000b,0x00000001,0x00050048,
    0x00000022,0x00000002,0x0000000b,0x00000003,0x00050048,0x00000022,0x00000003,0x0000000b,
    0x00000004,0x00020013,0x00000002,0x00030021,0x00000003,0x00000002,0x00040015,0x00000006,
    0x00000020,0x00000001,0x00040020,0x00000007,0x00000007,0x00000006,0x00040020,0x00000009,
    0x00000001,0x00000006,0x0004003b,0x00000009,0x0000000a,0x00000001,0x0004002b,0x00000006,
    0x0000000c,0x00000003,0x00030016,0x0000000e,0x00000020,0x00040017,0x0000000f,0x0000000e,
    0x00000002,0x00040020,0x00000010,0x00000007,0x0000000f,0x0004002b,0x00000006,0x00000013,
    0x00000001,0x00020014,0x00000014,0x0004002b,0x0000000e,0x00000016,0x40400000,0x0004002b,
    0x0000000e,0x00000017,0xbf800000,0x0004002b,0x00000006,0x0000001a,0x00000002,0x00040017,
    0x0000001e,0x0000000e,0x00000004,0x00040015,0x0000001f,0x00000020,0x00000000,0x0004002b,
    0x0000001f,0x00000020,0x00000001,0x0004001c,0x00000021,0x0000000e,0x00000020,0x0006001e,
    0x00000022,0x0000001e,0x0000000e,0x00000021,0x00000021,0x00040020,0x00000023,0x00000003,
    0x00000022,0x0004003b,0x00000023,0x00000024,0x00000003,0x0004002b,0x00000006,0x00000025,
    0x00000000,0x0004002b,0x0000000e,0x00000027,0x00000000,0x0004002b,0x0000000e,0x00000028,
    0x3f800000,0x00040020,0x0000002c,0x00000003,0x0000001e,0x00050036,0x00000002,0x00000004,
    0x00000000,0x00000003,0x000200f8,0x00000005,0x0004003b,0x00000007,0x00000008,0x00000007,
    0x0004003b,0x00000010,0x00000011,0x00000007,0x0004003d,0x00000006,0x0000000b,0x0000000a,
    0x0005008b,0x00000006,0x0000000d,0x0000000b,0x0000000c,0x0003003e,0x00000008,0x0000000d,
    0x0004003d,0x00000006,0x00000012,0x00000008,0x000500aa,0x00000014,0x00000015,0x00000012,
    0x00000013,0x000600a9,0x0000000e,0x00000018,0x00000015,0x00000016,0x00000017,0x0004003d,
    0x00000006,0x00000019,0x00000008,0x000500aa,0x00000014,0x0000001b,0x00000019,0x0000001a,
    0x000600a9,0x0000000e,0x0000001c,0x0000001b,0x00000016,0x00000017,0x00050050,0x0000000f,
    0x0000001d,0x00000018,0x0000001c,0x0003003e,0x00000011,0x0000001d,0x0004003d,0x0000000f,
    0x00000026,0x00000011,0x00050051,0x0000000e,0x00000029,0x00000026,0x00000000,0x00050051,
    0x0000000e,0x0000002a,0x00000026,0x00000001,0x00070050,0x0000001e,0x0000002b,0x00000029,
    0x0000002a,0x00000027,0x00000028,0x00050041,0x0000002c,0x0000002d,0x00000024,0x00000025,
    0x0003003e,0x0000002d,0x0000002b,0x000100fd,0x00010038
};

// DDGR stencil-in-color InputAttachment fragment shader with RelaxedPrecision (mediump):
//   c = subpassLoad(inColor); w = int(ceil(c.r * 255.0)) - 127 + 1; outColor = vec4(float(w + 127)/255.0, c.g, c.b, 1.0);
static const u32 sh_frag_mediump[] = {
    0x07230203,0x00010000,0x0008000b,0x00000033,0x00000000,0x00020011,0x00000001,0x00020011,
    0x00000028,0x0006000b,0x00000001,0x4c534c47,0x6474732e,0x3035342e,0x00000000,0x0003000e,
    0x00000000,0x00000001,0x0006000f,0x00000004,0x00000004,0x6e69616d,0x00000000,0x00000029,
    0x00030010,0x00000004,0x00000007,0x00030003,0x00000002,0x000001c2,0x00040005,0x00000004,
    0x6e69616d,0x00000000,0x00030005,0x00000009,0x00000063,0x00040005,0x0000000c,0x6f436e69,
    0x00726f6c,0x00030005,0x00000014,0x00000077,0x00030005,0x00000023,0x00000072,0x00050005,
    0x00000029,0x4374756f,0x726f6c6f,0x00000000,0x00030047,0x00000009,0x00000000,0x00030047,
    0x0000000c,0x00000000,0x00040047,0x0000000c,0x00000021,0x00000000,0x00040047,0x0000000c,
    0x00000022,0x00000000,0x00040047,0x0000000c,0x0000002b,0x00000000,0x00030047,0x0000000d,
    0x00000000,0x00030047,0x00000012,0x00000000,0x00030047,0x00000019,0x00000000,0x00030047,
    0x0000001b,0x00000000,0x00030047,0x0000001c,0x00000000,0x00030047,0x0000001d,0x00000000,
    0x00030047,0x0000001f,0x00000000,0x00030047,0x00000023,0x00000000,0x00030047,0x00000029,
    0x00000000,0x00040047,0x00000029,0x0000001e,0x00000000,0x00030047,0x0000002a,0x00000000,
    0x00030047,0x0000002d,0x00000000,0x00030047,0x00000030,0x00000000,0x00030047,0x00000032,
    0x00000000,0x00020013,0x00000002,0x00030021,0x00000003,0x00000002,0x00030016,0x00000006,
    0x00000020,0x00040017,0x00000007,0x00000006,0x00000004,0x00040020,0x00000008,0x00000007,
    0x00000007,0x00090019,0x0000000a,0x00000006,0x00000006,0x00000000,0x00000000,0x00000000,
    0x00000002,0x00000000,0x00040020,0x0000000b,0x00000000,0x0000000a,0x0004003b,0x0000000b,
    0x0000000c,0x00000000,0x00040015,0x0000000e,0x00000020,0x00000001,0x0004002b,0x0000000e,
    0x0000000f,0x00000000,0x00040017,0x00000010,0x0000000e,0x00000002,0x0005002c,0x00000010,
    0x00000011,0x0000000f,0x0000000f,0x00040020,0x00000013,0x00000007,0x0000000e,0x00040015,
    0x00000015,0x00000020,0x00000000,0x0004002b,0x00000015,0x00000016,0x00000000,0x00040020,
    0x00000017,0x00000007,0x00000006,0x0004002b,0x00000006,0x0000001a,0x437f0000,0x0004002b,
    0x0000000e,0x0000001e,0x0000007f,0x0004002b,0x0000000e,0x00000020,0x00000001,0x00040020,
    0x00000028,0x00000003,0x00000007,0x0004003b,0x00000028,0x00000029,0x00000003,0x0004002b,
    0x00000015,0x0000002b,0x00000001,0x0004002b,0x00000015,0x0000002e,0x00000002,0x0004002b,
    0x00000006,0x00000031,0x3f800000,0x00050036,0x00000002,0x00000004,0x00000000,0x00000003,
    0x000200f8,0x00000005,0x0004003b,0x00000008,0x00000009,0x00000007,0x0004003b,0x00000013,
    0x00000014,0x00000007,0x0004003b,0x00000017,0x00000023,0x00000007,0x0004003d,0x0000000a,
    0x0000000d,0x0000000c,0x00050062,0x00000007,0x00000012,0x0000000d,0x00000011,0x0003003e,
    0x00000009,0x00000012,0x00050041,0x00000017,0x00000018,0x00000009,0x00000016,0x0004003d,
    0x00000006,0x00000019,0x00000018,0x00050085,0x00000006,0x0000001b,0x00000019,0x0000001a,
    0x0006000c,0x00000006,0x0000001c,0x00000001,0x00000009,0x0000001b,0x0004006e,0x0000000e,
    0x0000001d,0x0000001c,0x00050082,0x0000000e,0x0000001f,0x0000001d,0x0000001e,0x0003003e,
    0x00000014,0x0000001f,0x0004003d,0x0000000e,0x00000021,0x00000014,0x00050080,0x0000000e,
    0x00000022,0x00000021,0x00000020,0x0003003e,0x00000014,0x00000022,0x0004003d,0x0000000e,
    0x00000024,0x00000014,0x00050080,0x0000000e,0x00000025,0x00000024,0x0000001e,0x0004006f,
    0x00000006,0x00000026,0x00000025,0x00050088,0x00000006,0x00000027,0x00000026,0x0000001a,
    0x0003003e,0x00000023,0x00000027,0x0004003d,0x00000006,0x0000002a,0x00000023,0x00050041,
    0x00000017,0x0000002c,0x00000009,0x0000002b,0x0004003d,0x00000006,0x0000002d,0x0000002c,
    0x00050041,0x00000017,0x0000002f,0x00000009,0x0000002e,0x0004003d,0x00000006,0x00000030,
    0x0000002f,0x00070050,0x00000007,0x00000032,0x0000002a,0x0000002d,0x00000030,0x00000031,
    0x0003003e,0x00000029,0x00000032,0x000100fd,0x00010038
};

#if !defined(GUEST_MODE)
static size_t strip_relaxed(const u32* src, size_t words, u32* dst) {
    memcpy(dst, src, 5 * 4);
    size_t out = 5, i = 5;
    while (i < words) {
        u32 w = src[i], op = w & 0xffffu, len = w >> 16;
        if (!len || i + len > words) return words;
        if ((op == 71 && len == 3 && src[i + 2] == 0) || (op == 72 && len == 4 && src[i + 3] == 0)) {
            i += len;
            continue;
        }
        memcpy(dst + out, src + i, len * 4);
        out += len;
        i += len;
    }
    return out;
}
#endif

static VkInstance inst;
static VkDevice dev;
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr gdpa;
#define VI(n) ((PFN_##n)gipa(inst, #n))
#define VD(n) ((PFN_##n)gdpa(dev, #n))

// Runs a 4-layer overlapping-triangle DDGR InputAttachment self-loop render pass into `img` (W x H)
// cleared to R=127/255, G=0x20/255, B=0x40/255, A=1.0, and signals `sigSem` (or uses OHOS release).
static VkResult run_ddgr_pass(VkQueue q, VkImage img, u32 W, u32 H, const u32* frag, size_t fragBytes,
                              VkSemaphore waitSem, VkSemaphore sigSem, VkFence fence) {
    VkImageViewCreateInfo vci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, img,
        VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageView view = VK_NULL_HANDLE;
    if (VkResult r = VD(vkCreateImageView)(dev, &vci, nullptr, &view)) return r;

    VkAttachmentDescription att = {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT,
        VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
        VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL};
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_GENERAL};
    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.inputAttachmentCount = 1;
    sub.pInputAttachments = &ref;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency dep = {0, 0,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_INPUT_ATTACHMENT_READ_BIT,
        VK_DEPENDENCY_BY_REGION_BIT};
    VkRenderPassCreateInfo rpci = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0,
        1, &att, 1, &sub, 1, &dep};
    VkRenderPass rp = VK_NULL_HANDLE;
    if (VkResult r = VD(vkCreateRenderPass)(dev, &rpci, nullptr, &rp)) return r;

    VkFramebufferCreateInfo fbci = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, rp, 1, &view, W, H, 1};
    VkFramebuffer fb = VK_NULL_HANDLE;
    if (VkResult r = VD(vkCreateFramebuffer)(dev, &fbci, nullptr, &fb)) return r;

    VkDescriptorSetLayoutBinding bind = {0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dslci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &bind};
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VD(vkCreateDescriptorSetLayout)(dev, &dslci, nullptr, &dsl);
    VkPipelineLayoutCreateInfo plci = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 0, nullptr};
    VkPipelineLayout pl = VK_NULL_HANDLE;
    VD(vkCreatePipelineLayout)(dev, &plci, nullptr, &pl);

    VkDescriptorPoolSize psz = {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1};
    VkDescriptorPoolCreateInfo dpci = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &psz};
    VkDescriptorPool dp = VK_NULL_HANDLE;
    VD(vkCreateDescriptorPool)(dev, &dpci, nullptr, &dp);
    VkDescriptorSetAllocateInfo dsai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dp, 1, &dsl};
    VkDescriptorSet ds = VK_NULL_HANDLE;
    VD(vkAllocateDescriptorSets)(dev, &dsai, &ds);
    VkDescriptorImageInfo dii = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet wds = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 0, 0, 1,
        VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, &dii, nullptr, nullptr};
    VD(vkUpdateDescriptorSets)(dev, 1, &wds, 0, nullptr);

    VkShaderModuleCreateInfo vsci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof sh_vert, sh_vert};
    VkShaderModuleCreateInfo fsci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, fragBytes, frag};
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    if (VkResult r = VD(vkCreateShaderModule)(dev, &vsci, nullptr, &vs)) return r;
    if (VkResult r = VD(vkCreateShaderModule)(dev, &fsci, nullptr, &fs)) return r;

    VkPipelineShaderStageCreateInfo stages[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr}
    };
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkViewport vp = {0, 0, (float)W, (float)H, 0, 1};
    VkRect2D sc = {{0, 0}, {W, H}};
    VkPipelineViewportStateCreateInfo vps = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, &vp, 1, &sc};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba = {};
    cba.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo cbs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &cba};
    VkGraphicsPipelineCreateInfo gpci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpci.stageCount = 2; gpci.pStages = stages;
    gpci.pVertexInputState = &vi; gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vps; gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms; gpci.pColorBlendState = &cbs;
    gpci.layout = pl; gpci.renderPass = rp; gpci.subpass = 0;
    VkPipeline pipe = VK_NULL_HANDLE;
    if (VkResult r = VD(vkCreateGraphicsPipelines)(dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &pipe)) return r;

    VkCommandPoolCreateInfo cpci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0};
    VkCommandPool cp = VK_NULL_HANDLE;
    VD(vkCreateCommandPool)(dev, &cpci, nullptr, &cp);
    VkCommandBufferAllocateInfo cbai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, cp, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VD(vkAllocateCommandBuffers)(dev, &cbai, &cb);

    VkCommandBufferBeginInfo cbbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VD(vkBeginCommandBuffer)(cb, &cbbi);
    VkClearValue clr = {{{127.0f / 255.0f, 32.0f / 255.0f, 64.0f / 255.0f, 1.0f}}};
    VkRenderPassBeginInfo rpbi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, rp, fb, {{0, 0}, {W, H}}, 1, &clr};
    VD(vkCmdBeginRenderPass)(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    VD(vkCmdBindPipeline)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VD(vkCmdBindDescriptorSets)(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, nullptr);
    // Draw 4 overlapping full-screen triangles in a single draw call!
    VD(vkCmdDraw)(cb, 12, 1, 0, 0);
    VD(vkCmdEndRenderPass)(cb);
    VD(vkEndCommandBuffer)(cb);

    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr,
        waitSem ? 1u : 0u, waitSem ? &waitSem : nullptr, waitSem ? &stage : nullptr,
        1, &cb, sigSem ? 1u : 0u, sigSem ? &sigSem : nullptr};
    VkResult sr = VD(vkQueueSubmit)(q, 1, &si, fence);
    VD(vkQueueWaitIdle)(q);

    VD(vkDestroyCommandPool)(dev, cp, nullptr);
    VD(vkDestroyPipeline)(dev, pipe, nullptr);
    VD(vkDestroyShaderModule)(dev, vs, nullptr);
    VD(vkDestroyShaderModule)(dev, fs, nullptr);
    VD(vkDestroyDescriptorPool)(dev, dp, nullptr);
    VD(vkDestroyPipelineLayout)(dev, pl, nullptr);
    VD(vkDestroyDescriptorSetLayout)(dev, dsl, nullptr);
    VD(vkDestroyFramebuffer)(dev, fb, nullptr);
    VD(vkDestroyRenderPass)(dev, rp, nullptr);
    VD(vkDestroyImageView)(dev, view, nullptr);
    return sr;
}

#if defined(GUEST_MODE)
// ---- PART 2: Musl guest running inside libmsh.so container runtime ----
struct BufferHandle { int fd, width, stride, height, size, format; u64 usage; void* virAddr; u64 phyAddr; u32 reserveFds, reserveInts; int reserve[2]; };
struct VkNativeBufferOHOS { VkStructureType sType; const void* pNext; BufferHandle* handle; };
typedef VkResult (VKAPI_PTR *PFN_vkQueueSignalReleaseImageOHOS)(VkQueue, u32, const VkSemaphore*, VkImage, int*);

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    puts("=== [Part 2] Musl Guest -> vulkan.msh.so -> vulkan.android.so -> Bionic Bridge -> PowerVR ===");
    void* icd = dlopen("/vendor/lib64/passthrough/vulkan.msh.so", RTLD_NOW | RTLD_LOCAL);
    if (!say("dlopen(/vendor/lib64/passthrough/vulkan.msh.so) in musl", icd != nullptr)) {
        printf("    dlerror: %s\n", dlerror());
        return 1;
    }
    if (auto neg = (PFN_vkNegotiateLoaderICDInterfaceVersion)dlsym(icd, "vk_icdNegotiateLoaderICDInterfaceVersion")) {
        u32 v = 5; neg(&v);
    }
    gipa = (PFN_vkGetInstanceProcAddr)dlsym(icd, "vk_icdGetInstanceProcAddr");
    if (!say("vk_icdGetInstanceProcAddr resolved", gipa != nullptr)) return 1;

    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "pvr_guest", 1, "msh", 1, VK_API_VERSION_1_3};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &ai};
    VkResult r = ((PFN_vkCreateInstance)gipa(nullptr, "vkCreateInstance"))(&ici, nullptr, &inst);
    if (!say("vkCreateInstance across musl->Bionic bridge", r == VK_SUCCESS, r)) return 1;

    u32 count = 0;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    r = VI(vkEnumeratePhysicalDevices)(inst, &count, nullptr);
    if (!say("vkEnumeratePhysicalDevices count >= 1", r == VK_SUCCESS && count >= 1, r)) return 1;
    count = 1;
    VI(vkEnumeratePhysicalDevices)(inst, &count, &pd);

    VkPhysicalDeviceProperties props = {};
    VI(vkGetPhysicalDeviceProperties)(pd, &props);
    printf("    Bridged GPU: %s (vendorID=0x%x, deviceID=0x%x, api=%u.%u.%u, drv=%u)\n",
           props.deviceName, props.vendorID, props.deviceID,
           props.apiVersion >> 22, (props.apiVersion >> 12) & 0x3ff, props.apiVersion & 0xfff, props.driverVersion);
    say("Bridged vendorID == 0x1010 (Imagination PowerVR)", props.vendorID == 0x1010, props.vendorID);

    u32 extCount = 0;
    VI(vkEnumerateDeviceExtensionProperties)(pd, nullptr, &extCount, nullptr);
    auto* exts = (VkExtensionProperties*)calloc(extCount, sizeof(VkExtensionProperties));
    VI(vkEnumerateDeviceExtensionProperties)(pd, nullptr, &extCount, exts);
    auto hasExt = [&](const char* name) {
        for (u32 i = 0; i < extCount; ++i) if (!strcmp(exts[i].extensionName, name)) return true;
        return false;
    };
    say("VK_OHOS_native_buffer exposed by vulkan.msh.so", hasExt("VK_OHOS_native_buffer"));
    say("VK_OHOS_external_memory exposed by vulkan.msh.so", hasExt("VK_OHOS_external_memory"));
    say("VK_KHR_shader_float_controls2 hidden on PowerVR", !hasExt("VK_KHR_shader_float_controls2"));
    say("VK_EXT_shader_tile_image hidden on PowerVR", !hasExt("VK_EXT_shader_tile_image"));
    free(exts);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &prio};
    const char* reqExts[] = {"VK_OHOS_native_buffer", "VK_OHOS_external_memory"};
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, nullptr, 0, 1, &qci, 0, nullptr, 2, reqExts, nullptr};
    r = VI(vkCreateDevice)(pd, &dci, nullptr, &dev);
    if (!say("vkCreateDevice with OHOS extensions across bridge", r == VK_SUCCESS, r)) return 1;
    gdpa = VI(vkGetDeviceProcAddr);
    VkQueue q = VK_NULL_HANDLE;
    VD(vkGetDeviceQueue)(dev, 0, 0, &q);

    // Zero-copy host-visible VkBuffer via bridge's /dev/dma_heap/system synthetic memory types
    VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, 4096,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE};
    VkBuffer buf = VK_NULL_HANDLE;
    r = VD(vkCreateBuffer)(dev, &bci, nullptr, &buf);
    VkMemoryRequirements mr = {};
    VD(vkGetBufferMemoryRequirements)(dev, buf, &mr);
    VkPhysicalDeviceMemoryProperties mp = {};
    VI(vkGetPhysicalDeviceMemoryProperties)(pd, &mp);
    int hostType = -1;
    for (u32 i = 0; i < mp.memoryTypeCount; ++i) {
        if ((mr.memoryTypeBits & (1u << i)) &&
            (mp.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
            (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            hostType = (int)i; break;
        }
    }
    say("Zero-copy HOST_VISIBLE|HOST_COHERENT memory type synthesized", hostType >= 0, hostType);
    if (hostType >= 0) {
        VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, (u32)hostType};
        VkDeviceMemory bmem = VK_NULL_HANDLE;
        void* mapped = nullptr;
        r = VD(vkAllocateMemory)(dev, &mai, nullptr, &bmem);
        if (!r) r = VD(vkBindBufferMemory)(dev, buf, bmem, 0);
        if (!r) r = VD(vkMapMemory)(dev, bmem, 0, 256, 0, &mapped);
        say("Zero-copy DMA-BUF VkBuffer map across processes", !r && mapped != nullptr, r);
        if (mapped) { memset(mapped, 0xa5, 256); VD(vkUnmapMemory)(dev, bmem); }
        if (bmem) VD(vkFreeMemory)(dev, bmem, nullptr);
    }
    VD(vkDestroyBuffer)(dev, buf, nullptr);

    // Shared OHOS NativeBuffer (256x256 RGBA8888, 128-byte aligned stride 1024) + 4-layer DDGR InputAttachment pass
    const u32 W = 256, H = 256, S = 1024;
    size_t sz = (size_t)S * H;
    int fd = dma_alloc(sz);
    if (!say("Guest /dev/dma_heap/system alloc (256x256)", fd >= 0, errno)) return 1;
    u8* cpuPtr = (u8*)mmap(nullptr, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    dma_sync(fd, false); memset(cpuPtr, 0, sz); dma_sync(fd, true);

    BufferHandle bh = {};
    bh.fd = fd; bh.width = W; bh.stride = S; bh.height = H; bh.size = (int)sz; bh.format = 12; bh.usage = 0x308;
    VkNativeBufferOHOS nb = {(VkStructureType)1000453001, nullptr, &bh};
    VkImageCreateInfo imci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &nb, 0, VK_IMAGE_TYPE_2D,
        VK_FORMAT_UNDEFINED, {W, H, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
    VkImage img = VK_NULL_HANDLE;
    r = VD(vkCreateImage)(dev, &imci, nullptr, &img);
    if (!say("vkCreateImage(VkNativeBufferOHOS) dma-buf import", r == VK_SUCCESS, r)) return 1;

    VkSemaphoreCreateInfo sci = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore renderDone = VK_NULL_HANDLE;
    VD(vkCreateSemaphore)(dev, &sci, nullptr, &renderDone);
    // Pass UNSTRIPPED sh_frag_mediump: icd.cc must automatically strip RelaxedPrecision on PowerVR!
    r = run_ddgr_pass(q, img, W, H, sh_frag_mediump, sizeof sh_frag_mediump, VK_NULL_HANDLE, renderDone, VK_NULL_HANDLE);
    say("4-layer overlapping DDGR InputAttachment draw via bridge", r == VK_SUCCESS, r);

    auto relFn = (PFN_vkQueueSignalReleaseImageOHOS)gdpa(dev, "vkQueueSignalReleaseImageOHOS");
    int releaseFd = -1;
    r = relFn ? relFn(q, 1, &renderDone, img, &releaseFd) : VK_ERROR_FEATURE_NOT_PRESENT;
    say("vkQueueSignalReleaseImageOHOS exports SYNC_FD", r == VK_SUCCESS && releaseFd >= 0, r);
    if (releaseFd >= 0) {
        pollfd pfd = {releaseFd, POLLIN, 0};
        say("Exported SYNC_FD signals completion via poll()", poll(&pfd, 1, 3000) == 1);
        close(releaseFd);
    }

    dma_sync(fd, false);
    u32 badPx = 0, samplePx = ((const u32*)cpuPtr)[0];
    for (u32 i = 0; i < W * H; ++i) {
        if (((const u32*)cpuPtr)[i] != 0xff402083u) ++badPx;
    }
    dma_sync(fd, true);
    printf("    Pixel[0] = 0x%08x (expected 0xff402083: R=%u == 127+4), mismatched=%u/%u\n",
           samplePx, samplePx & 0xffu, badPx, W * H);
    say("All 65,536 pixels == 127+4 (ROAA + RelaxedPrecision fix)", badPx == 0, badPx);

    VD(vkDestroySemaphore)(dev, renderDone, nullptr);
    VD(vkDestroyImage)(dev, img, nullptr);
    VD(vkDestroyDevice)(dev, nullptr);
    VI(vkDestroyInstance)(inst, nullptr);
    munmap(cpuPtr, sz);
    close(fd);
    return bad != 0;
}

#else
// ---- PART 1: Android Bionic Host Milestone + Container Bridge Harness ----
typedef void (*pfn_spawn)(int, u64);
typedef DTimeline* (*pfn_timeline)();

struct BridgeServer {
    int listenFd;
    pfn_spawn spawnFn;
};

static bool recv_dmsg(int s, DMsg& m) {
    ssize_t r;
    do r = recv(s, &m, sizeof m, 0); while (r < 0 && errno == EINTR);
    return r >= (ssize_t)D_HEAD;
}

static void* bridge_accept_loop(void* arg) {
    auto* srv = (BridgeServer*)arg;
    while (true) {
        int c = accept4(srv->listenFd, nullptr, nullptr, SOCK_CLOEXEC);
        if (c < 0) break;
        DMsg m = {};
        if (recv_dmsg(c, m) && m.type == D_VULKAN) {
            srv->spawnFn(c, m.seq);
        }
        close(c);
    }
    return nullptr;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    puts("=== [Part 1] Direct Host PowerVR D-Series Vulkan & Hardware Sharing Milestone ===");
    void* libvk = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!say("dlopen(libvulkan.so)", libvk != nullptr)) return 1;
    gipa = (PFN_vkGetInstanceProcAddr)dlsym(libvk, "vkGetInstanceProcAddr");
    if (!say("vkGetInstanceProcAddr", gipa != nullptr)) return 1;

    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "pvr_host", 1, "msh", 1, VK_API_VERSION_1_3};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &ai};
    VkResult r = ((PFN_vkCreateInstance)gipa(nullptr, "vkCreateInstance"))(&ici, nullptr, &inst);
    if (!say("vkCreateInstance", r == VK_SUCCESS, r)) return 1;

    u32 count = 1;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    r = VI(vkEnumeratePhysicalDevices)(inst, &count, &pd);
    if (!say("vkEnumeratePhysicalDevices", r >= 0 && count >= 1, r)) return 1;

    VkPhysicalDeviceDriverProperties drv = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 pp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &drv};
    VI(vkGetPhysicalDeviceProperties2)(pd, &pp);
    printf("    GPU: %s | vendor=0x%x | device=0x%x | Vulkan %u.%u.%u | drvVer=%u (%s %s)\n",
           pp.properties.deviceName, pp.properties.vendorID, pp.properties.deviceID,
           pp.properties.apiVersion >> 22, (pp.properties.apiVersion >> 12) & 0x3ff, pp.properties.apiVersion & 0xfff,
           pp.properties.driverVersion, drv.driverName, drv.driverInfo);
    say("PowerVR D-Series detected (vendorID == 0x1010)", pp.properties.vendorID == 0x1010, pp.properties.vendorID);

    // Check DRM format modifier support vs linear fallback
    VkFormat checkFmts[] = {
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_FORMAT_B8G8R8A8_UNORM,
        VK_FORMAT_A2B10G10R10_UNORM_PACK32,
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16
    };
    const char* fmtNames[] = {"RGBA8888", "BGRA8888", "RGBA1010102", "RGBA16F", "NV12", "P010"};
    for (int i = 0; i < 6; ++i) {
        VkDrmFormatModifierPropertiesListEXT ml = {VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
        VkFormatProperties2 fp2 = {VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, &ml};
        VI(vkGetPhysicalDeviceFormatProperties2)(pd, checkFmts[i], &fp2);
        printf("    Format %-12s: drmModifiers=%u, linearFeatures=0x%x, optimalFeatures=0x%x\n",
               fmtNames[i], ml.drmFormatModifierCount,
               fp2.formatProperties.linearTilingFeatures, fp2.formatProperties.optimalTilingFeatures);
    }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &prio};
    const char* hostExts[] = {
        "VK_KHR_external_memory_fd",
        "VK_EXT_external_memory_dma_buf",
        "VK_EXT_image_drm_format_modifier",
        "VK_ANDROID_external_memory_android_hardware_buffer",
        "VK_EXT_queue_family_foreign",
        "VK_KHR_external_semaphore_fd",
        "VK_KHR_external_fence_fd",
        "VK_KHR_push_descriptor",
        "VK_KHR_sampler_ycbcr_conversion"
    };
    VkPhysicalDeviceTimelineSemaphoreFeatures tsf = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, nullptr, VK_TRUE};
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &tsf, 0, 1, &qci, 0, nullptr, 9, hostExts, nullptr};
    r = VI(vkCreateDevice)(pd, &dci, nullptr, &dev);
    if (!say("vkCreateDevice with external memory/AHB/sync_fd", r == VK_SUCCESS, r)) return 1;
    gdpa = VI(vkGetDeviceProcAddr);
    VkQueue q = VK_NULL_HANDLE;
    VD(vkGetDeviceQueue)(dev, 0, 0, &q);

    // AHardwareBuffer swapchain-compatible allocation & Vulkan import
    AHardwareBuffer_Desc ahd = {1280, 2772, 1, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY,
        0, 0, 0};
    AHardwareBuffer* ahb = nullptr;
    int ar = AHardwareBuffer_allocate(&ahd, &ahb);
    if (say("AHardwareBuffer_allocate(1280x2772 OVERLAY|FB)", ar == 0 && ahb != nullptr, ar)) {
        AHardwareBuffer_Desc got = {};
        AHardwareBuffer_describe(ahb, &got);
        printf("    Pixel PowerVR Gralloc AHB stride = %u pixels (%u bytes/row)\n", got.stride, got.stride * 4);
        VkAndroidHardwareBufferFormatPropertiesANDROID ahbf = {VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
        VkAndroidHardwareBufferPropertiesANDROID ahbp = {VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID, &ahbf};
        auto getAhbProps = (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)gdpa(dev, "vkGetAndroidHardwareBufferPropertiesANDROID");
        r = getAhbProps(dev, ahb, &ahbp);
        say("vkGetAndroidHardwareBufferPropertiesANDROID", r == VK_SUCCESS && ahbp.memoryTypeBits != 0, r);
        AHardwareBuffer_release(ahb);
    }

    // Linear YUV (NV12) dma-buf fallback verification on PowerVR (where NV12 has 0 DRM modifiers)
    {
        int yuvFd = dma_alloc(256 * 256 * 3 / 2);
        VkExternalMemoryImageCreateInfo emi = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr,
            VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        VkImageCreateInfo yci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &emi, 0, VK_IMAGE_TYPE_2D,
            VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, {256, 256, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT,
            VK_IMAGE_TILING_LINEAR, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
        VkImage yimg = VK_NULL_HANDLE;
        r = VD(vkCreateImage)(dev, &yci, nullptr, &yimg);
        say("NV12 VK_IMAGE_TILING_LINEAR dma-buf fallback image", r == VK_SUCCESS, r);
        if (yimg) VD(vkDestroyImage)(dev, yimg, nullptr);
        if (yuvFd >= 0) close(yuvFd);
    }

    // Direct PowerVR 4-layer DDGR InputAttachment + SYNC_FD export/import test
    {
        const u32 W = 256, H = 256, S = 1024;
        size_t sz = (size_t)S * H;
        int fd = dma_alloc(sz);
        u8* ptr = (u8*)mmap(nullptr, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        VkSubresourceLayout lay = {0, sz, S, 0, 0};
        VkImageDrmFormatModifierExplicitCreateInfoEXT mod = {VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT, nullptr, 0, 1, &lay};
        VkExternalMemoryImageCreateInfo emi = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, &mod, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        VkImageCreateInfo ici2 = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &emi, 0, VK_IMAGE_TYPE_2D,
            VK_FORMAT_R8G8B8A8_UNORM, {W, H, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
        VkImage img = VK_NULL_HANDLE;
        r = VD(vkCreateImage)(dev, &ici2, nullptr, &img);
        VkMemoryFdPropertiesKHR fdp = {VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
        ((PFN_vkGetMemoryFdPropertiesKHR)gdpa(dev, "vkGetMemoryFdPropertiesKHR"))(dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &fdp);
        VkMemoryRequirements mr = {};
        VD(vkGetImageMemoryRequirements)(dev, img, &mr);
        u32 bits = (fdp.memoryTypeBits & mr.memoryTypeBits) ? (fdp.memoryTypeBits & mr.memoryTypeBits) : fdp.memoryTypeBits;
        VkMemoryDedicatedAllocateInfo dai = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, img, VK_NULL_HANDLE};
        VkImportMemoryFdInfoKHR imf = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, &dai, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, dup(fd)};
        VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imf, sz, (u32)__builtin_ctz(bits)};
        VkDeviceMemory mem = VK_NULL_HANDLE;
        r = VD(vkAllocateMemory)(dev, &mai, nullptr, &mem);
        if (!r) r = VD(vkBindImageMemory)(dev, img, mem, 0);
        say("Direct DMA-BUF DRM_FORMAT_MODIFIER_LINEAR import & bind", r == VK_SUCCESS, r);

        // 1) Demonstrate raw unstripped mediump FP16 rounding behavior on PowerVR hardware
        run_ddgr_pass(q, img, W, H, sh_frag_mediump, sizeof sh_frag_mediump, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE);
        dma_sync(fd, false);
        u32 rawVal = ((const u32*)ptr)[0] & 0xffu;
        dma_sync(fd, true);
        printf("    Raw mediump (RelaxedPrecision) 4-layer byte = %u (127->128 FP16 drift reproduces if != 131)\n", rawVal);

        // 2) Run with stripped RelaxedPrecision + SYNC_FD export & import chain
        u32 stripped[sizeof(sh_frag_mediump) / 4];
        size_t sWords = strip_relaxed(sh_frag_mediump, sizeof(sh_frag_mediump) / 4, stripped);
        VkExportSemaphoreCreateInfo esci = {VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO, nullptr, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
        VkSemaphoreCreateInfo sci = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &esci, 0};
        VkSemaphore sigSem = VK_NULL_HANDLE;
        VD(vkCreateSemaphore)(dev, &sci, nullptr, &sigSem);
        r = run_ddgr_pass(q, img, W, H, stripped, sWords * 4, VK_NULL_HANDLE, sigSem, VK_NULL_HANDLE);
        int syncFd = -1;
        VkSemaphoreGetFdInfoKHR gfi = {VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR, nullptr, sigSem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
        r = ((PFN_vkGetSemaphoreFdKHR)gdpa(dev, "vkGetSemaphoreFdKHR"))(dev, &gfi, &syncFd);
        say("Direct vkGetSemaphoreFdKHR(SYNC_FD) export", r == VK_SUCCESS && syncFd >= 0, r);
        if (syncFd >= 0) {
            pollfd pfd = {syncFd, POLLIN, 0};
            say("Direct SYNC_FD poll() signaled", poll(&pfd, 1, 2000) == 1);
            close(syncFd);
        }
        dma_sync(fd, false);
        u32 wrong = 0;
        for (u32 i = 0; i < W * H; ++i) if (((const u32*)ptr)[i] != 0xff402083u) ++wrong;
        dma_sync(fd, true);
        say("Stripped RelaxedPrecision 4-layer ROAA == 131 on all pixels", wrong == 0, wrong);

        VD(vkDestroySemaphore)(dev, sigSem, nullptr);
        VD(vkDestroyImage)(dev, img, nullptr);
        VD(vkFreeMemory)(dev, mem, nullptr);
        munmap(ptr, sz);
        close(fd);
    }

    // Test DisplayTimeline (libandroidvkspawn.so)
    void* spawnLib = dlopen("./libandroidvkspawn.so", RTLD_NOW | RTLD_LOCAL);
    if (say("dlopen(./libandroidvkspawn.so)", spawnLib != nullptr)) {
        auto tlFn = (pfn_timeline)dlsym(spawnLib, "android_vk_timeline");
        DTimeline* tl = tlFn ? tlFn() : nullptr;
        if (say("DisplayTimeline init (mode 2 timeline->SYNC_FD)", tl != nullptr)) {
            int f1 = tl->enqueue(tl, 1);
            int f2 = tl->enqueue(tl, 2);
            pollfd p1 = {f1, POLLIN, 0}, p2 = {f2, POLLIN, 0};
            bool pre = f1 >= 0 && f2 >= 0 && poll(&p1, 1, 0) == 0 && poll(&p2, 1, 0) == 0;
            say("DisplayTimeline SYNC_FDs unsignaled before release()", pre);
            // Out-of-order release(2) then release(1) tests bitmask coalescing in AndroidDisplay::complete!
            tl->release(tl, 2, true);
            bool mid = poll(&p2, 1, 0) == 0;
            tl->release(tl, 1, true);
            bool post = poll(&p1, 1, 2000) == 1 && poll(&p2, 1, 2000) == 1;
            say("DisplayTimeline out-of-order release signals both SYNC_FDs", mid && post);
            if (f1 >= 0) close(f1);
            if (f2 >= 0) close(f2);
            tl->detach(tl);
        }

        // Launch Part 2 inside libmsh.so container runtime if root dir argument is given!
        if (argc > 1) {
            const char* root = argv[1];
            unlink("./run/arena");
            pid_t daemonPid = fork();
            if (daemonPid == 0) {
                int logFd = open("./msh_d.log", O_CREAT | O_WRONLY | O_TRUNC, 0644);
                if (logFd >= 0) { dup2(logFd, 1); dup2(logFd, 2); close(logFd); }
                execl("./msh", "./msh", "-d", root, nullptr);
                _exit(127);
            }
            u64 magic = 0;
            for (int tries = 0; tries < 60 && !magic; ++tries) {
                usleep(50000);
                int afd = open("./run/arena", O_RDONLY | O_CLOEXEC);
                if (afd >= 0) {
                    if (read(afd, &magic, 8) != 8) magic = 0;
                    close(afd);
                }
            }
            if (say("libmsh.so daemon started & wrote run/arena magic", magic != 0)) {
                int lfd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
                sockaddr_un addr = {};
                addr.sun_family = AF_UNIX;
                addr.sun_path[0] = '\0';
                addr.sun_path[1] = 'm';
                for (int i = 0; i < 8; ++i)
                    addr.sun_path[2 + i] = "0123456789abcdef"[(magic >> (60 - 4 * i)) & 15];
                size_t k = strlen(MSHDISP);
                memcpy(addr.sun_path + 10, MSHDISP, k);
                socklen_t alen = (socklen_t)(offsetof(sockaddr_un, sun_path) + 10 + k);
                if (say("Bind container abstract MSHDISP SOCK_SEQPACKET",
                        lfd >= 0 && !bind(lfd, (sockaddr*)&addr, alen) && !listen(lfd, 16), errno)) {
                    BridgeServer srv = {lfd, (pfn_spawn)dlsym(spawnLib, "android_vk_spawn")};
                    pthread_t th;
                    pthread_create(&th, nullptr, bridge_accept_loop, &srv);

                    pid_t guestPid = fork();
                    if (guestPid == 0) {
                        execl("./msh", "./msh", root, "/bin/pvr_guest", "pvr_guest", nullptr);
                        _exit(127);
                    }
                    int status = 0;
                    waitpid(guestPid, &status, 0);
                    say("Container musl pvr_guest exited cleanly (code 0)", WIFEXITED(status) && WEXITSTATUS(status) == 0, status);

                    shutdown(lfd, SHUT_RDWR);
                    close(lfd);
                    pthread_join(th, nullptr);
                }
            }
            kill(daemonPid, SIGKILL);
            waitpid(daemonPid, nullptr, 0);
        }
    }

    VD(vkDestroyDevice)(dev, nullptr);
    VI(vkDestroyInstance)(inst, nullptr);
    printf("\n=== SUMMARY: %s (%d failures) ===\n", bad == 0 ? "ALL MILESTONES PASSED" : "FAILED", bad);
    return bad != 0;
}
#endif
