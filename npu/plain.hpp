// The little that is left for the GPU: the game's own picture (compressed, and on some games turned) drawn once into plain memory
// the DSP can read, and before that made small for the search. Drawn, not computed: a process with nothing but compute work makes the
// driver hold the GPU at its highest clock. Whoever includes this has now(), VK, DIE and Map.
#pragma once
#include "lease.hpp"
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>

#include <android/hardware_buffer.h>
#include <linux/sync_file.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {
// When a fence was done, 0 if it is not known. Closes it.
int64_t when(int fd) {
    if (fd < 0) return 0;
    pollfd p{fd, POLLIN, 0};
    poll(&p, 1, 200);
    sync_fence_info f[4]{};
    sync_file_info i{};
    i.num_fences = 4, i.sync_fence_info = reinterpret_cast<uintptr_t>(f);
    int64_t t = 0;
    if (!ioctl(fd, SYNC_IOC_FILE_INFO, &i))
        for (uint32_t k = 0; k < i.num_fences && k < 4; ++k) t = std::max<int64_t>(t, int64_t(f[k].timestamp_ns));
    close(fd);
    return t;
}

struct Plain {
    static constexpr uint32_t LW = 640;
    uint32_t W = 1920, H = 1080, LH = 360;
    std::string name;  // of the GPU
    int64_t drawn = 0, had = 0;  // after queueing: when the game had drawn its picture, and when the first part of ours was ready
    bool timed = false;          // both are of a new picture

    void open(uint32_t w, uint32_t h, const std::function<std::vector<uint8_t>(const char*)>& load) {
        W = w, H = h, LH = H == 960 ? 480 : 360;
        VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        ai.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ii.pApplicationInfo = &ai;
        VkInstance in;
        VK(vkCreateInstance(&ii, nullptr, &in));
        uint32_t n = 1;
        VkPhysicalDevice pd;
        vkEnumeratePhysicalDevices(in, &n, &pd);
        if (!n) DIE("no GPU");
        VkPhysicalDeviceProperties pr;
        vkGetPhysicalDeviceProperties(pd, &pr);
        name = pr.deviceName;
        const char* ext[] = {"VK_ANDROID_external_memory_android_hardware_buffer", "VK_EXT_queue_family_foreign", "VK_EXT_global_priority", "VK_KHR_external_semaphore_fd", "VK_KHR_external_fence_fd"};
        const float one = 1;
        VkDeviceQueueGlobalPriorityCreateInfoEXT high{VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_EXT, nullptr, VK_QUEUE_GLOBAL_PRIORITY_HIGH_EXT};
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, &high};
        qi.queueCount = 1, qi.pQueuePriorities = &one;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.queueCreateInfoCount = 1, di.pQueueCreateInfos = &qi;
        di.enabledExtensionCount = uint32_t(std::size(ext)), di.ppEnabledExtensionNames = ext;
        VK(vkCreateDevice(pd, &di, nullptr, &dev));
        vkGetDeviceQueue(dev, 0, 0, &queue);
        proc(properties, "vkGetAndroidHardwareBufferPropertiesANDROID");
        proc(importSemaphore, "vkImportSemaphoreFdKHR");
        proc(fenceFd, "vkGetFenceFdKHR");

        VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK(vkCreateSampler(dev, &sc, nullptr, &nearest));
        sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
        VK(vkCreateSampler(dev, &sc, nullptr, &linear));
        const VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 1, li.pBindings = &b;
        VkDescriptorSetLayout l;
        VK(vkCreateDescriptorSetLayout(dev, &li, nullptr, &l));
        const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
        VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pi.setLayoutCount = 1, pi.pSetLayouts = &l, pi.pushConstantRangeCount = 1, pi.pPushConstantRanges = &range;
        VK(vkCreatePipelineLayout(dev, &pi, nullptr, &layout));
        pass = renderPass(VK_IMAGE_LAYOUT_UNDEFINED), second = renderPass(VK_IMAGE_LAYOUT_GENERAL);
        const VkShaderModule v = shader(load("npu_plain_vert.spv"));
        const VkShaderModule plain = shader(load("npu_plain.spv"));
        big = pipeline(v, plain, W, H), up = pipeline(v, plain, H, W);
        little = pipeline(v, shader(load(H == 960 ? "npu_look960.spv" : "npu_look.spv")), LW, LH);
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 1, dp.poolSizeCount = 1, dp.pPoolSizes = &size;
        VkDescriptorPool pool;
        VK(vkCreateDescriptorPool(dev, &dp, nullptr, &pool));
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &l};
        VK(vkAllocateDescriptorSets(dev, &sa, &set));
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0};
        VkCommandPool commands;
        VK(vkCreateCommandPool(dev, &cp, nullptr, &commands));
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, commands, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 3};
        VK(vkAllocateCommandBuffers(dev, &ca, cb));
        VkExportFenceCreateInfo ef{VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO, nullptr, VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT};
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, &ef, 0};
        for (VkFence& f : fence) VK(vkCreateFence(dev, &fi, nullptr, &f));
        VkSemaphoreCreateInfo se{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(dev, &se, nullptr, &wait));
    }

    // Starts on a picture of the game, queued at `queued`: first `small`, then `to`, each submitted by itself, so that the DSP can begin
    // with the first. Null for `small`: the upper half of `to` comes first. `ready`: the fence of the game's drawing, ours from now on,
    // or -1. `way`: how the panel stands, 1 or 2 (dsp/share.h); `tall`: the game has drawn its picture that way itself. `screen`: one for the
    // screen, turned so that the display hardware has nothing to turn; upright() gives its fence. The picture stays the caller's. May be
    // called long before the game has drawn: the GPU waits for that, and begun() does.
    void take(AHardwareBuffer* from, int ready, AHardwareBuffer* to, AHardwareBuffer* small, AHardwareBuffer* screen, int way, bool tall, int64_t queued) {
        AHardwareBuffer_Desc q;
        AHardwareBuffer_describe(from, &q);
        const bool other = tall ? q.width != H || q.height != W : q.width != W || q.height != H;  // to be made larger or smaller
        const int turn = (tall ? way : 0) + (other ? 4 : 0);
        whole();
        settle(part[2]);  // its fence was not wanted
        since = queued;
        Im &s = image(from, false), &d = image(to, true);
        const VkDescriptorImageInfo x{other ? linear : nearest, s.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &x, nullptr, nullptr};
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
        game = copyFd(ready);

        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(cb[0], &begin));
        VkImageMemoryBarrier in{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_QUEUE_FAMILY_FOREIGN_EXT, 0, s.im, ALL};
        vkCmdPipelineBarrier(cb[0], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &in);
        if (small) draw(cb[0], pass, little, image(small, true), {{0, 0}, {LW, LH}}, turn);
        else draw(cb[0], pass, big, d, {{0, 0}, {W, H / 2}}, turn);
        VK(vkEndCommandBuffer(cb[0]));
        VkSubmitInfo su{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        su.commandBufferCount = 1, su.pCommandBuffers = &cb[0];
        const VkPipelineStageFlags at = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        if (ready >= 0) {
            const VkImportSemaphoreFdInfoKHR i{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR, nullptr, wait, VK_SEMAPHORE_IMPORT_TEMPORARY_BIT, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT, ready};
            VK(importSemaphore(dev, &i));
            su.waitSemaphoreCount = 1, su.pWaitSemaphores = &wait, su.pWaitDstStageMask = &at;
        }
        VK(vkQueueSubmit(queue, 1, &su, fence[0]));

        VK(vkBeginCommandBuffer(cb[1], &begin));
        vkCmdPipelineBarrier(cb[1], at, at, 0, 0, nullptr, 0, nullptr, 0, nullptr);  // what the first part waited for, this one has waited for too
        if (small) draw(cb[1], pass, big, d, {{0, 0}, {W, H}}, turn);
        else draw(cb[1], second, big, d, {{0, int32_t(H / 2)}, {W, H - H / 2}}, turn);
        VK(vkEndCommandBuffer(cb[1]));
        VK(vkBeginCommandBuffer(cb[2], &begin));
        vkCmdPipelineBarrier(cb[2], at, at, 0, 0, nullptr, 0, nullptr, 0, nullptr);
        draw(cb[2], pass, up, image(screen, true), {{0, 0}, {H, W}}, tall ? 0 : 3 - way);  // back the other way
        VK(vkEndCommandBuffer(cb[2]));
        for (int k = 1; k < 3; ++k) {
            VkSubmitInfo s2{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            s2.commandBufferCount = 1, s2.pCommandBuffers = &cb[k];
            VK(vkQueueSubmit(queue, 1, &s2, fence[k]));
        }
        for (int k = 0; k < 3; ++k) {
            const VkFenceGetFdInfoKHR g{VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR, nullptr, fence[k], VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT};
            VK(fenceFd(dev, &g, &part[k]));
        }
        first = true;
    }

    // Until the game has drawn it. The DSP is called then, and waits for the parts itself: it needs that long to wake up.
    void begun() {
        if (game >= 0) {
            pollfd p{game, POLLIN, 0};
            poll(&p, 1, 1000);
        }
    }

    // The fence of the picture for the screen, the caller's from then on.
    int upright() {
        return copyFd(part[2]);  // keep our own for the next reuse of cb[2] and its descriptor set
    }

    // When nothing reads the game's picture any more; a fence of the caller's.
    int done() const { return copyFd(part[2]); }

    bool working() const { return part[1] >= 0; }

    // Until the first part is there.
    void top() {
        if (!first) return;
        first = false;
        if (!npu_output::ready(part[0], 1000)) DIE("first GPU pass not complete");
        const int64_t h = when(part[0]);
        part[0] = -1;
        had = (h ? h : now()) - since;
        const int64_t t = when(game);
        game = -1;
        drawn = t ? t - since : 0;
        timed = true;
    }

    // Until all of it is.
    void whole() {
        top();
        settle(part[1]);
    }

private:
    static constexpr VkImageSubresourceRange ALL{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    static constexpr size_t GAME = 12;  // pictures of the game that are kept imported
    struct Im { VkImage im; VkDeviceMemory mem; VkImageView view; VkFramebuffer fb; bool ours; uint64_t used; };
    std::map<AHardwareBuffer*, Im> images;
    uint64_t uses = 0;
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkSampler nearest = VK_NULL_HANDLE, linear = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkRenderPass pass = VK_NULL_HANDLE, second = VK_NULL_HANDLE;  // the second keeps what is there
    VkPipeline big = VK_NULL_HANDLE, little = VK_NULL_HANDLE, up = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkCommandBuffer cb[3] = {};
    VkFence fence[3] = {};
    VkSemaphore wait = VK_NULL_HANDLE;
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID properties = nullptr;
    PFN_vkImportSemaphoreFdKHR importSemaphore = nullptr;
    PFN_vkGetFenceFdKHR fenceFd = nullptr;
    int part[3] = {-1, -1, -1}, game = -1;
    bool first = false;
    int64_t since = 0;

    template <class F> void proc(F& f, const char* n) {
        if (!(f = reinterpret_cast<F>(vkGetDeviceProcAddr(dev, n)))) DIE("missing %s", n);
    }

    static int copyFd(int fd) {
        if (fd < 0) return -1;
        const int f = dup(fd);
        if (f < 0) DIE("cannot duplicate GPU fence");
        return f;
    }
    static void settle(int& fd) {
        if (fd < 0) return;
        if (!npu_output::ready(fd, 1000)) DIE("GPU fence not complete");
        close(fd), fd = -1;
    }

    VkRenderPass renderPass(VkImageLayout from) {
        const VkAttachmentDescription a{0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                        VK_ATTACHMENT_STORE_OP_DONT_CARE, from, VK_IMAGE_LAYOUT_GENERAL};
        const VkAttachmentReference r{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription s{};
        s.colorAttachmentCount = 1, s.pColorAttachments = &r;
        VkRenderPassCreateInfo c{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        c.attachmentCount = 1, c.pAttachments = &a, c.subpassCount = 1, c.pSubpasses = &s;
        VkRenderPass p;
        VK(vkCreateRenderPass(dev, &c, nullptr, &p));
        return p;
    }

    VkShaderModule shader(const std::vector<uint8_t>& code) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.codeSize = code.size(), c.pCode = reinterpret_cast<const uint32_t*>(code.data());
        VkShaderModule m;
        VK(vkCreateShaderModule(dev, &c, nullptr, &m));
        return m;
    }

    VkPipeline pipeline(VkShaderModule v, VkShaderModule f, uint32_t w, uint32_t h) {
        VkPipelineShaderStageCreateInfo st[2]{};
        for (int k = 0; k < 2; ++k)
            st[k] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, k ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT, k ? f : v, "main", nullptr};
        const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        const VkViewport view{0, 0, float(w), float(h), 0, 1};
        const VkRect2D cut{{0, 0}, {w, h}};
        const VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, &view, 1, &cut};
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState ba{};
        ba.colorWriteMask = 15;
        VkPipelineColorBlendStateCreateInfo bl{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        bl.attachmentCount = 1, bl.pAttachments = &ba;
        const VkDynamicState scissor = VK_DYNAMIC_STATE_SCISSOR;
        const VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 1, &scissor};
        VkGraphicsPipelineCreateInfo c{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        c.stageCount = 2, c.pStages = st, c.pVertexInputState = &vi, c.pInputAssemblyState = &ia, c.pViewportState = &vs, c.pRasterizationState = &rs;
        c.pMultisampleState = &ms, c.pColorBlendState = &bl, c.pDynamicState = &dy, c.layout = layout, c.renderPass = pass;
        VkPipeline p;
        VK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &c, nullptr, &p));
        return p;
    }

    void draw(VkCommandBuffer c, VkRenderPass rp, VkPipeline p, const Im& to, VkRect2D area, int turn) {
        VkRenderPassBeginInfo b{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        b.renderPass = rp, b.framebuffer = to.fb, b.renderArea = area;
        vkCmdSetScissor(c, 0, 1, &area);
        vkCmdBeginRenderPass(c, &b, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(c, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &turn);
        vkCmdDraw(c, 3, 1, 0, 0);
        vkCmdEndRenderPass(c);
        const VkImageMemoryBarrier o{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, 0, VK_QUEUE_FAMILY_FOREIGN_EXT, to.im, ALL};
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &o);
    }

    // A buffer as a picture of ours, imported once. A game that changes its surface brings new ones: the oldest then goes.
    Im& image(AHardwareBuffer* b, bool ours) {
        if (const auto i = images.find(b); i != images.end()) return i->second.used = ++uses, i->second;
        if (!ours) {
            size_t n = 0;
            auto old = images.end();
            for (auto i = images.begin(); i != images.end(); ++i)
                if (!i->second.ours && (++n, old == images.end() || i->second.used < old->second.used)) old = i;
            if (n >= GAME) {
                vkDeviceWaitIdle(dev);
                vkDestroyImageView(dev, old->second.view, nullptr);
                vkDestroyImage(dev, old->second.im, nullptr);
                vkFreeMemory(dev, old->second.mem, nullptr);
                AHardwareBuffer_release(old->first);
                images.erase(old);
            }
        }
        AHardwareBuffer_Desc q;
        AHardwareBuffer_describe(b, &q);
        VkAndroidHardwareBufferFormatPropertiesANDROID f{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
        VkAndroidHardwareBufferPropertiesANDROID p{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID, &f};
        VK(properties(dev, b, &p));
        if (!f.format) DIE("format %u of the game is not plain colour", q.format);
        Im r{};
        r.ours = ours, r.used = ++uses;
        const VkExternalMemoryImageCreateInfo ex{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
        VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &ex};
        c.imageType = VK_IMAGE_TYPE_2D, c.format = f.format, c.extent = {q.width, q.height, 1}, c.mipLevels = c.arrayLayers = 1;
        c.samples = VK_SAMPLE_COUNT_1_BIT, c.usage = ours ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_SAMPLED_BIT;
        VK(vkCreateImage(dev, &c, nullptr, &r.im));
        const VkMemoryDedicatedAllocateInfo da{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, r.im, VK_NULL_HANDLE};
        const VkImportAndroidHardwareBufferInfoANDROID ii{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, &da, b};
        const VkMemoryAllocateInfo m{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &ii, p.allocationSize, uint32_t(__builtin_ctz(p.memoryTypeBits))};
        VK(vkAllocateMemory(dev, &m, nullptr, &r.mem));
        VK(vkBindImageMemory(dev, r.im, r.mem, 0));
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = r.im, v.viewType = VK_IMAGE_VIEW_TYPE_2D, v.format = f.format, v.subresourceRange = ALL;
        VK(vkCreateImageView(dev, &v, nullptr, &r.view));
        if (ours) {
            VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fc.renderPass = pass, fc.attachmentCount = 1, fc.pAttachments = &r.view, fc.width = q.width, fc.height = q.height, fc.layers = 1;
            VK(vkCreateFramebuffer(dev, &fc, nullptr, &r.fb));
        }
        AHardwareBuffer_acquire(b);
        return images[b] = r;
    }
};
}  // namespace
