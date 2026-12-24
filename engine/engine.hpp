// The Vulkan side of the live path (../live/live.cpp):
// AHardwareBuffer import, plan replay (../motion/mplan.py), swapchain with display timing.
#pragma once
#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window.h>
#include <media/NdkImageReader.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

#include "evict.hpp"
#include "stale.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// error level: some devices (Retroid) drop everything below it
#define LOG(...) __android_log_print(ANDROID_LOG_ERROR, FG_TAG, __VA_ARGS__)
// the last line printed is what the app shows as the reason
#define DIE(...) (std::printf(__VA_ARGS__), std::puts(""), std::fflush(stdout), __android_log_assert(nullptr, FG_TAG, __VA_ARGS__))
#define VK(x) do { const VkResult r_ = (x); if (r_ != VK_SUCCESS) DIE("%s -> %d", #x, int(r_)); } while (0)

namespace {
constexpr uint32_t NT = 4, RING = 8, TILE = 8;
constexpr VkShaderStageFlags STAGES = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr VkImageSubresourceRange RNG{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers LAY{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};

int64_t now() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}

struct Op { int32_t type, kernel, gx, gy, tex[4], out, barrier, ntex, pad, pc[32]; };
static_assert(sizeof(Op) == 176);
struct Img { int32_t fmt, w, h; VkImage im = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; };
// An imported buffer of the system. `pool`: where ds came from; `used`: when it was last imported (Engine::extClock).
struct Ext { VkImage im; VkImageView view; VkDescriptorSet ds[4]; VkDeviceMemory mem; VkDescriptorPool pool; uint64_t used; };
using Pic = std::shared_ptr<AImage>;  // a buffer of the system, given back when nobody reads it any more
Pic own(AImage* i) { return Pic(i, AImage_delete); }
using Fence = std::shared_ptr<VkFence_T>;  // shared by all that went to the GPU together, used again when nobody asks any more
// cb: motion, render: the pass that draws into the window
struct Frame { VkCommandBuffer cb, render; VkDescriptorSet ds; Fence fence; VkSemaphore acquired; Pic use[2]; bool timed, busy, again; };  // again: one more picture from the search of the frame before

// A plan and what belongs to it. There can be two, to change from one to the other between two frames (../live).
struct Work {
    int id = 0;
    std::vector<Img> img;  // 0, 1 = input slots, 2 = result (not made: it is drawn straight into the window)
    const Op* synth = nullptr;
    const Op* first[2]{};  // per slot: input -> brightness
    std::vector<Op> ops;
    std::vector<VkDescriptorSet> sets[2];
    std::vector<int> twin;  // image to use instead when the slots have changed roles
    std::vector<int> side;  // per op: 0, 1 = belongs to the pyramid of the older, newer frame, -1 = neither
    std::vector<int> kept;  // images a pair reads as the pair before left them
    bool pyramid[2]{};      // per slot: its pyramid is made and still fits
    bool fresh = true;      // nothing in its images yet
};

struct Engine : Work {
    VkInstance inst;
    VkPhysicalDevice pd;
    VkDevice dev;
    VkQueue q;
    uint32_t qf = 0;
    bool high = false;  // the queue runs before normal ones
    float tick = 1;
    bool qualcomm = false;
    VkPhysicalDeviceMemoryProperties mem;
    VkCommandPool pool;
    VkDescriptorPool dp;
    VkSampler smp;
    VkDescriptorSetLayout dsl, ydsl = VK_NULL_HANDLE;
    VkPipelineLayout pl, ypl;
    VkPipeline ypipe;
    VkSampler ysmp;
    VkSamplerYcbcrConversion yconv;
    std::map<AHardwareBuffer*, Ext> ext;
    uint64_t extClock = 0;
    std::vector<VkPipeline> pipes;
    std::vector<std::string> kernels;
    bool direct = false;   // set before init(): the slots are captured buffers themselves, not copies (../live)
    VkImageView view[2]{};  // what the slots show
    Pic pic[2];             // the captured buffers behind them
    VkRenderPass pass, passOff;  // into the window, into an image to be copied
    VkPipeline drawMid, drawReal, drawOwn = VK_NULL_HANDLE;  // drawOwn: for a plan whose last kernel is not synth
    std::vector<VkFramebuffer> fb;
    // Draw interpolated frames with one colour for up to 2x2 pixels where the picture has no fine detail (rate.comp).
    bool coarse = false;  // wanted; set before init(), which clears it where that does not work
    Img rate{};           // the shading rate of every tile
    VkRenderPass passCoarse = VK_NULL_HANDLE, passCoarseOff = VK_NULL_HANDLE;
    VkPipeline drawCoarse = VK_NULL_HANDLE, ratePipe = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> fbCoarse;  // empty if the window has another size than the picture
    int32_t W = 0, H = 0;
    VkQueryPool qp;
    std::vector<VkFence> idle;
    Frame ring[RING + 1]{};  // the extra one is for a frame recorded ahead (../live)
    uint32_t head = 0;
    uint32_t acquireLimit = 1;  // maximum images held at once with guaranteed acquisition progress
    uint32_t images = 5;  // of the window

    VkSurfaceKHR surf = VK_NULL_HANDLE;
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    ANativeWindow* win = nullptr;  // the window behind surf, owned by the caller; kept to rebuild the swapchain
    VkExtent2D ex{};       // of its images
    bool turns = false;    // draw the picture the way the panel lies, where the system says how; set before openWindow()
    int turn = 0;          // quarter turns to the right in the images of the window
    std::vector<VkImageView> fbViews;  // every view framebuffer() made, the offscreen one included
    std::vector<VkImageView> scViews;  // the subset belonging to sc; only these die with it
    std::vector<VkImage> si;
    std::vector<VkSemaphore> done;
    PFN_vkGetPastPresentationTimingGOOGLE past = nullptr;
    PFN_vkGetRefreshCycleDurationGOOGLE cycle = nullptr;
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID ahbProps = nullptr;
    bool displayTiming = false;  // VK_GOOGLE_display_timing is on and its entry points resolved; off = untimed presents
    bool fences = false;  // the GPU can wait for a fence of the system
    Stale stale;  // when to rebuild the swapchain after OUT_OF_DATE (stale.hpp)
    uint64_t refresh = 8333333;

    int cur = 0;      // slot of the newest real frame
    int64_t phase = 0;  // time of a real refresh, from presentation feedback
    int64_t sentAt = 0;  // when the last frame was handed to the system
    std::vector<double> gpu;  // GPU ms of the motion search
    std::vector<double> out[2];  // GPU ms of drawing into the window: real frames, interpolated ones
    float when = .5f;  // which moment between the two frames to draw (0 to 1); only a plan with `mid` can do others than the middle
    int marks = 0;  // white squares at the top left
    bool bar = false;
    bool black = false;  // draw() shows a black picture instead (BFI): no pipeline, the marks and what is above still go on
    std::function<std::vector<uint8_t>(const std::string&)> load;

    virtual ~Engine() = default;
    virtual int64_t plan() = 0;  // wanted display time (ns) of the frame being presented
    virtual void blind() {}  // instead of it, without display timing
    virtual void above(VkCommandBuffer, bool /*coarse pass*/) {}  // draw over the finished picture of the window; its images are turned

    VkExtent2D upright() const { return turn & 1 ? VkExtent2D{ex.height, ex.width} : ex; }  // the window as one sees it

    // Where a rectangle of an upright window of size `full` lies after t quarter turns to the right.
    static VkRect2D turned(const VkRect2D& r, const VkExtent2D& full, int t) {
        const int32_t x = r.offset.x, y = r.offset.y, w = int32_t(r.extent.width), h = int32_t(r.extent.height), W = int32_t(full.width), H = int32_t(full.height);
        const VkOffset2D o = t == 1 ? VkOffset2D{H - y - h, x} : t == 2 ? VkOffset2D{W - x - w, H - y - h} : t == 3 ? VkOffset2D{y, W - x - w} : r.offset;
        return {o, t & 1 ? VkExtent2D{r.extent.height, r.extent.width} : r.extent};
    }
    virtual void shown(uint32_t id, int64_t at) = 0;

    uint32_t pid = 1;
    uint32_t memType(uint32_t bits, VkMemoryPropertyFlags want) {
        for (uint32_t t = 0; t < mem.memoryTypeCount; ++t)
            if ((bits >> t & 1u) && (mem.memoryTypes[t].propertyFlags & want) == want) return t;
        DIE("memory type");
    }

    VkPipeline pipeline(const std::vector<uint8_t>& code, VkPipelineLayout layout) {
        const VkShaderModule mod = module(code);
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module = mod;
        ci.stage.pName = "main";
        ci.layout = layout;
        VkPipeline p;
        VK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p));
        vkDestroyShaderModule(dev, mod, nullptr);
        return p;
    }

    VkShaderModule module(const std::vector<uint8_t>& code) {
        std::vector<uint32_t> w(code.size() / 4);
        std::memcpy(w.data(), code.data(), w.size() * 4);
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = w.size() * 4;
        mi.pCode = w.data();
        VkShaderModule mod;
        VK(vkCreateShaderModule(dev, &mi, nullptr, &mod));
        return mod;
    }

    VkRenderPass renderPass(VkImageLayout last) {
        const VkAttachmentDescription a{0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
                                        VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, last};
        const VkAttachmentReference r{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription s{};
        s.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        s.colorAttachmentCount = 1;
        s.pColorAttachments = &r;
        const VkPipelineStageFlags o = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        const VkSubpassDependency d[2] = {{VK_SUBPASS_EXTERNAL, 0, o, o, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
                                          {0, VK_SUBPASS_EXTERNAL, o, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0}};
        VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        ci.attachmentCount = ci.subpassCount = 1;
        ci.pAttachments = &a;
        ci.pSubpasses = &s;
        ci.dependencyCount = 2;
        ci.pDependencies = d;
        VkRenderPass p;
        VK(vkCreateRenderPass(dev, &ci, nullptr, &p));
        return p;
    }

    // The same with a shading rate per tile, written by rate.comp just before.
    VkRenderPass coarsePass(VkImageLayout last) {
        VkAttachmentDescription2 a[2] = {{VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2}, {VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2}};
        for (auto& x : a) x.samples = VK_SAMPLE_COUNT_1_BIT, x.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, x.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a[0].format = VK_FORMAT_R8G8B8A8_UNORM, a[1].format = VK_FORMAT_R8_UINT;
        a[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, a[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        a[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE, a[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a[0].finalLayout = last;
        a[1].initialLayout = a[1].finalLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;
        const VkAttachmentReference2 c{VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2, nullptr, 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT};
        const VkAttachmentReference2 r{VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2, nullptr, 1, VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR, VK_IMAGE_ASPECT_COLOR_BIT};
        const VkFragmentShadingRateAttachmentInfoKHR fr{VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR, nullptr, &r, {TILE, TILE}};
        VkSubpassDescription2 s{VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2, &fr};
        s.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        s.colorAttachmentCount = 1;
        s.pColorAttachments = &c;
        VkSubpassDependency2 d[2] = {{VK_STRUCTURE_TYPE_SUBPASS_DEPENDENCY_2}, {VK_STRUCTURE_TYPE_SUBPASS_DEPENDENCY_2}};
        d[0].srcSubpass = d[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        d[0].srcStageMask = d[0].dstStageMask = d[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        d[0].dstAccessMask = d[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        d[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        d[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        VkRenderPassCreateInfo2 ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2};
        ci.attachmentCount = ci.dependencyCount = 2;
        ci.pAttachments = a;
        ci.subpassCount = 1;
        ci.pSubpasses = &s;
        ci.pDependencies = d;
        const auto make = PFN_vkCreateRenderPass2KHR(vkGetDeviceProcAddr(dev, "vkCreateRenderPass2KHR"));
        if (!make) DIE("missing vkCreateRenderPass2KHR");
        VkRenderPass p;
        VK(make(dev, &ci, nullptr, &p));
        return p;
    }

    VkPipeline drawing(const std::string& frag, bool tiles = false, VkPipelineLayout over = VK_NULL_HANDLE) {  // over: blended, with a layout of its own
        const VkShaderModule v = module(load("window.spv")), f = module(load(frag));
        VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT, st[0].module = v;
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT, st[1].module = f;
        st[0].pName = st[1].pName = "main";
        const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState ba{};
        ba.colorWriteMask = 15;
        if (over) {
            ba.blendEnable = VK_TRUE;
            ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        }
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &ba;
        const VkDynamicState dy[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        ds.dynamicStateCount = 2;
        ds.pDynamicStates = dy;
        VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        ci.stageCount = 2;
        ci.pStages = st;
        ci.pVertexInputState = &vi;
        ci.pInputAssemblyState = &ia;
        ci.pViewportState = &vp;
        ci.pRasterizationState = &rs;
        ci.pMultisampleState = &ms;
        ci.pColorBlendState = &cb;
        ci.pDynamicState = &ds;
        ci.layout = over ? over : pl;
        ci.renderPass = tiles ? passCoarse : pass;
        VkPipelineFragmentShadingRateStateCreateInfoKHR fr{VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR};
        fr.fragmentSize = {1, 1};
        fr.combinerOps[0] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
        fr.combinerOps[1] = over ? VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR : VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR;
        if (tiles) ci.pNext = &fr;
        VkPipeline p;
        VK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p));
        vkDestroyShaderModule(dev, v, nullptr);
        vkDestroyShaderModule(dev, f, nullptr);
        return p;
    }

    // tiles: another one for the view the last call made, with the shading rate
    VkFramebuffer framebuffer(VkImage im, uint32_t w, uint32_t h, bool tiles = false) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = im;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R8G8B8A8_UNORM;
        vi.subresourceRange = RNG;
        if (!tiles) {
            fbViews.emplace_back();
            VK(vkCreateImageView(dev, &vi, nullptr, &fbViews.back()));
        }
        const VkImageView at[2] = {fbViews.back(), rate.view};
        VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        ci.renderPass = tiles ? passCoarse : pass;
        ci.attachmentCount = tiles ? 2 : 1;
        ci.layers = 1;
        ci.pAttachments = at;
        ci.width = w;
        ci.height = h;
        VkFramebuffer f;
        VK(vkCreateFramebuffer(dev, &ci, nullptr, &f));
        return f;
    }

    void layouts(const VkSampler* fixed, uint32_t ntex, uint32_t pcSize, VkDescriptorSetLayout& d, VkPipelineLayout& p) {
        std::vector<VkDescriptorSetLayoutBinding> b;
        for (uint32_t k = 0; k < ntex; ++k) b.push_back({k, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, STAGES, fixed});
        b.push_back({NT, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = uint32_t(b.size());
        li.pBindings = b.data();
        VK(vkCreateDescriptorSetLayout(dev, &li, nullptr, &d));
        const VkPushConstantRange r{STAGES, 0, pcSize};
        VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pi.setLayoutCount = 1;
        pi.pSetLayouts = &d;
        pi.pushConstantRangeCount = 1;
        pi.pPushConstantRanges = &r;
        VK(vkCreatePipelineLayout(dev, &pi, nullptr, &p));
    }

    VkDescriptorSet set(VkDescriptorSetLayout layout, const std::vector<VkDescriptorImageInfo>& tex, VkImageView out) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = dp;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &layout;
        VkDescriptorSet ds;
        VK(vkAllocateDescriptorSets(dev, &ai, &ds));
        const VkDescriptorImageInfo oi{VK_NULL_HANDLE, out, VK_IMAGE_LAYOUT_GENERAL};
        std::vector<VkWriteDescriptorSet> w;
        for (uint32_t k = 0; k <= tex.size(); ++k) {
            const bool o = k == tex.size();
            VkWriteDescriptorSet s{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            s.dstSet = ds;
            s.dstBinding = o ? NT : k;
            s.descriptorCount = 1;
            s.descriptorType = o ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            s.pImageInfo = o ? &oi : &tex[k];
            w.push_back(s);
        }
        vkUpdateDescriptorSets(dev, uint32_t(w.size()), w.data(), 0, nullptr);
        return ds;
    }

    void barrier(VkCommandBuffer cb, VkImage im, VkImageLayout from, VkImageLayout to, uint32_t qFrom = VK_QUEUE_FAMILY_IGNORED, uint32_t qTo = VK_QUEUE_FAMILY_IGNORED) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = qFrom;
        b.dstQueueFamilyIndex = qTo;
        b.image = im;
        b.subresourceRange = RNG;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    // all = also against the passes that draw into the window
    void sync(VkCommandBuffer cb, bool all = false) {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        const VkPipelineStageFlags s = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | (all ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : 0);
        vkCmdPipelineBarrier(cb, s, s, 0, 1, &b, 0, nullptr, 0, nullptr);
    }

    std::vector<VkDescriptorImageInfo> inputs(const Work& w, const Op& o, int par) const {
        std::vector<VkDescriptorImageInfo> t;
        for (int k = 0; k < o.ntex; ++k) t.push_back({smp, w.img.at(size_t(par ? w.twin.at(size_t(o.tex[k])) : o.tex[k])).view, VK_IMAGE_LAYOUT_GENERAL});
        return t;
    }

    static bool hasExt(const std::vector<VkExtensionProperties>& have, const char* name) {
        return std::any_of(have.begin(), have.end(), [name](const auto& e) { return !std::strcmp(e.extensionName, name); });
    }

    // The two-call enumeration idiom, retrying when the list grows between the calls (VK_INCOMPLETE).
    template <typename T, typename F>
    static std::vector<T> enumerate(F&& call) {
        uint32_t n = 0;
        VK(call(&n, nullptr));
        std::vector<T> v;
        for (;;) {
            v.assign(n, {});
            uint32_t m = n;
            const VkResult r = call(&m, v.data());
            if (r == VK_SUCCESS) {
                v.resize(m);
                return v;
            }
            if (r != VK_INCOMPLETE) DIE("enumerate -> %d", int(r));
            VK(call(&n, nullptr));
        }
    }

    // Tiles of 8x8 with a rate each, from a compute shader?
    bool coarseWorks(const std::vector<VkExtensionProperties>& have) const {
        for (const char* n : {"VK_KHR_create_renderpass2", "VK_KHR_fragment_shading_rate"})
            if (!hasExt(have, n)) return false;
        VkPhysicalDeviceFragmentShadingRateFeaturesKHR f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f, {}};
        vkGetPhysicalDeviceFeatures2(pd, &f2);
        VkPhysicalDeviceFragmentShadingRatePropertiesKHR p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &p, {}};
        vkGetPhysicalDeviceProperties2(pd, &p2);
        VkFormatProperties r8;
        vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_R8_UINT, &r8);
        constexpr VkFormatFeatureFlags need = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
        const VkExtent2D lo = p.minFragmentShadingRateAttachmentTexelSize, hi = p.maxFragmentShadingRateAttachmentTexelSize;
        return f.pipelineFragmentShadingRate && f.attachmentFragmentShadingRate && (r8.optimalTilingFeatures & need) == need &&
            std::max(lo.width, lo.height) <= TILE && std::min(hi.width, hi.height) >= TILE;
    }

    void init() {
        VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        ai.apiVersion = VK_API_VERSION_1_1;
        const char* ie[] = {"VK_KHR_surface", "VK_KHR_android_surface"};
        const auto ihave = enumerate<VkExtensionProperties>(
            [](uint32_t* n, VkExtensionProperties* e) { return vkEnumerateInstanceExtensionProperties(nullptr, n, e); });
        for (const char* name : ie)
            if (!hasExt(ihave, name)) DIE("missing instance extension %s", name);
        VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ii.pApplicationInfo = &ai;
        ii.enabledExtensionCount = 2;
        ii.ppEnabledExtensionNames = ie;
        VK(vkCreateInstance(&ii, nullptr, &inst));
        // The first GPU with a queue family that does both graphics and compute; everything runs on that one queue.
        const auto gpus = enumerate<VkPhysicalDevice>(
            [this](uint32_t* n, VkPhysicalDevice* g) { return vkEnumeratePhysicalDevices(inst, n, g); });
        if (gpus.empty()) DIE("no GPU");
        const VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        std::vector<VkQueueFamilyProperties> fam;
        pd = VK_NULL_HANDLE;
        for (const VkPhysicalDevice gpu : gpus) {
            uint32_t n = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
            fam.assign(n, {});
            vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, fam.data());
            fam.resize(n);
            for (uint32_t k = 0; k < n; ++k)
                if (fam[k].queueCount && (fam[k].queueFlags & need) == need) {
                    pd = gpu, qf = k;
                    break;
                }
            if (pd) break;
        }
        if (!pd) DIE("no GPU with a graphics+compute queue family");
        VkPhysicalDeviceProperties pr;
        vkGetPhysicalDeviceProperties(pd, &pr);
        tick = pr.limits.timestampPeriod;
        qualcomm = pr.vendorID == 0x5143;
        std::printf("GPU: %s, Vulkan %u.%u.%u, driver %x\n", pr.deviceName, VK_API_VERSION_MAJOR(pr.apiVersion), VK_API_VERSION_MINOR(pr.apiVersion), VK_API_VERSION_PATCH(pr.apiVersion), pr.driverVersion);
        std::fflush(stdout);
        if (pr.apiVersion < VK_API_VERSION_1_1) DIE("Vulkan 1.1 required, GPU has %u.%u", VK_API_VERSION_MAJOR(pr.apiVersion), VK_API_VERSION_MINOR(pr.apiVersion));
        // The features enabled below, checked first so the reason names the feature instead of a bare device error.
        VkPhysicalDeviceFeatures avail;
        vkGetPhysicalDeviceFeatures(pd, &avail);
        if (!avail.shaderStorageImageExtendedFormats) DIE("missing feature shaderStorageImageExtendedFormats");
        VkPhysicalDeviceSamplerYcbcrConversionFeatures yavail{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES};
        VkPhysicalDeviceFeatures2 favail{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &yavail, {}};
        vkGetPhysicalDeviceFeatures2(pd, &favail);
        if (!yavail.samplerYcbcrConversion) DIE("missing feature samplerYcbcrConversion");
        if (!fam[qf].timestampValidBits || !tick) DIE("missing feature queue timestamps");
        vkGetPhysicalDeviceMemoryProperties(pd, &mem);
        const float prio = 1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex = qf;
        qi.queueCount = 1;
        qi.pQueuePriorities = &prio;
        const auto have = enumerate<VkExtensionProperties>(
            [this](uint32_t* n, VkExtensionProperties* e) { return vkEnumerateDeviceExtensionProperties(pd, nullptr, n, e); });
        // Required: without one of these there is no path at all, so name it and stop.
        std::vector<const char*> de = {"VK_KHR_swapchain", "VK_ANDROID_external_memory_android_hardware_buffer", "VK_EXT_queue_family_foreign"};
        for (const char* name : de)
            if (!hasExt(have, name)) DIE("missing device extension %s", name);
        // Optional: each only turns its own feature off (untimed presents, CPU fence waits, normal queue priority).
        displayTiming = hasExt(have, "VK_GOOGLE_display_timing") && !std::getenv("FG_NOTIMING");
        fences = hasExt(have, "VK_KHR_external_semaphore_fd");
        high = hasExt(have, "VK_EXT_global_priority");
        if (!displayTiming) std::printf("display timing: off, VK_GOOGLE_display_timing missing\n");
        if (!fences) std::printf("external semaphore fd: off, VK_KHR_external_semaphore_fd missing\n");
        if (!high) std::printf("global priority: off, VK_EXT_global_priority missing\n");
        if (displayTiming) de.push_back("VK_GOOGLE_display_timing");
        if (fences) de.push_back("VK_KHR_external_semaphore_fd");
        VkPhysicalDeviceFragmentShadingRateFeaturesKHR rf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
        if (coarse && !coarseWorks(have)) coarse = false, std::printf("VRS: not supported\n");
        if (coarse) de.push_back("VK_KHR_create_renderpass2"), de.push_back("VK_KHR_fragment_shading_rate");
        // A frame made late is worthless, so our short jobs go before the game's. Some drivers refuse; then normal priority.
        VkDeviceQueueGlobalPriorityCreateInfoEXT gp{VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_EXT};
        gp.globalPriority = VK_QUEUE_GLOBAL_PRIORITY_HIGH_EXT;
        if (high) de.push_back("VK_EXT_global_priority");  // the last one, see below
        VkPhysicalDeviceSamplerYcbcrConversionFeatures yf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES};
        yf.samplerYcbcrConversion = VK_TRUE;
        rf.pipelineFragmentShadingRate = rf.attachmentFragmentShadingRate = VK_TRUE;
        if (coarse) yf.pNext = &rf;
        VkPhysicalDeviceFeatures ft{};
        ft.shaderStorageImageExtendedFormats = VK_TRUE;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.pNext = &yf;
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
        di.enabledExtensionCount = uint32_t(de.size());
        if (high) qi.pNext = &gp;
        di.ppEnabledExtensionNames = de.data();
        di.pEnabledFeatures = &ft;
        if (high && vkCreateDevice(pd, &di, nullptr, &dev) != VK_SUCCESS) {
            high = false;
            de.pop_back();  // VK_EXT_global_priority was last
            di.enabledExtensionCount = uint32_t(de.size());
            qi.pNext = nullptr;
        }
        if (!high) VK(vkCreateDevice(pd, &di, nullptr, &dev));
        vkGetDeviceQueue(dev, qf, 0, &q);
        past = PFN_vkGetPastPresentationTimingGOOGLE(vkGetDeviceProcAddr(dev, "vkGetPastPresentationTimingGOOGLE"));
        cycle = PFN_vkGetRefreshCycleDurationGOOGLE(vkGetDeviceProcAddr(dev, "vkGetRefreshCycleDurationGOOGLE"));
        if (displayTiming && (!past || !cycle)) {
            displayTiming = false;
            std::printf("display timing: off, entry point missing (past %d, cycle %d)\n", past != nullptr, cycle != nullptr);
        }
        ahbProps = PFN_vkGetAndroidHardwareBufferPropertiesANDROID(vkGetDeviceProcAddr(dev, "vkGetAndroidHardwareBufferPropertiesANDROID"));
        if (!ahbProps) DIE("missing vkGetAndroidHardwareBufferPropertiesANDROID");
        // ../live loads vkImportSemaphoreFdKHR itself when fences is on; do not let it find a null there.
        if (fences && !vkGetDeviceProcAddr(dev, "vkImportSemaphoreFdKHR")) {
            fences = false;
            std::printf("external semaphore fd: off, vkImportSemaphoreFdKHR missing\n");
        }

        VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        ci.queueFamilyIndex = qf;
        VK(vkCreateCommandPool(dev, &ci, nullptr, &pool));
        for (auto& f : ring) {
            VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ca.commandPool = pool;
            ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            ca.commandBufferCount = 1;
            VK(vkAllocateCommandBuffers(dev, &ca, &f.cb));
            VK(vkAllocateCommandBuffers(dev, &ca, &f.render));
            const VkSemaphoreCreateInfo sm{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            VK(vkCreateSemaphore(dev, &sm, nullptr, &f.acquired));
        }
        VkQueryPoolCreateInfo qpi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpi.queryCount = (RING + 2) * 3;  // the last three are for the capture (../live)
        VK(vkCreateQueryPool(dev, &qpi, nullptr, &qp));
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK(vkCreateSampler(dev, &sci, nullptr, &smp));
        layouts(nullptr, NT, 128, dsl, pl);
        // Sets come from: two plans x two parities x ops, the ring, and two per imported
        // YUV buffer (EXT_MAX of them). Sized well past that sum so adding plan ops
        // cannot exhaust the pool and abort in set(); the memory cost is trivial.
        const VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1024}};
        VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;  // those of a forgotten buffer, see forget()
        dpi.maxSets = 1024;
        dpi.poolSizeCount = 2;
        dpi.pPoolSizes = ps;
        VK(vkCreateDescriptorPool(dev, &dpi, nullptr, &dp));

        read(*this, "plan.bin");
        for (size_t k = 0; k < 2; ++k) view[k] = img[k].view;

        pass = renderPass(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        passOff = renderPass(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        drawMid = drawing("synth_frag.spv");
        if (const std::string& k = kernels.at(size_t(synth->kernel)); k != "synth") drawOwn = drawing(k + "_frag.spv");  // hud_synth, mid
        drawReal = drawing("show.spv");
        // Not with the light plan, which has less to gain.
        coarseKernel = synth->kernel;
        if (coarse) std::printf("VRS: %s\n", fits(*synth) ? "on" : "off with this plan");
        coarse = coarse && fits(*synth);
        if (coarse) {
            const int32_t side = int32_t((uint32_t(std::max(W, H)) + TILE - 1) / TILE);  // square: for the window either way up
            rate = {3, side, side};
            image(rate);
            passCoarse = coarsePass(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            passCoarseOff = coarsePass(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            drawCoarse = drawing(kernels.at(size_t(coarseKernel)) + "_frag.spv", true);
            ratePipe = pipeline(load("rate.spv"), pl);
        }
        VkDescriptorSetAllocateInfo fa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        fa.descriptorPool = dp;
        fa.descriptorSetCount = 1;
        fa.pSetLayouts = &dsl;
        for (auto& f : ring) VK(vkAllocateDescriptorSets(dev, &fa, &f.ds));
        LOG("ready: %s, plan %dx%d, %zu ops", pr.deviceName, W, H, ops.size());
    }

    int32_t coarseKernel = -1;  // what drawCoarse draws
    bool fits(const Op& s) const { return s.kernel == coarseKernel && !s.pc[5]; }  // pc[5]: light

    bool anyTime() const { return kernels[size_t(synth->kernel)] == "mid"; }

    void read(Work& to, const char* name) {
        auto& [id, img, synth, first, ops, sets, twin, side, kept, pyramid, fresh] = to;
        const auto file = load(name);
        int32_t h[7];
        std::memcpy(h, file.data(), sizeof h);
        if (std::memcmp(h, "FGI1", 4) != 0 || h[1] != 1 ||
            file.size() != sizeof h + size_t(h[4]) * 32 + size_t(h[5]) * 12 + size_t(h[6]) * sizeof(Op)) DIE("bad plan");
        if (W && (W != h[2] || H != h[3])) DIE("plans of two sizes");
        W = h[2];
        H = h[3];
        const uint8_t* p = file.data() + sizeof h;
        std::vector<std::string> names;
        for (int k = 0; k < h[4]; ++k, p += 32) names.emplace_back(reinterpret_cast<const char*>(p));
        if (kernels.empty()) kernels = names, pipes.resize(names.size());
        if (kernels != names) DIE("plans with different kernels");
        img.resize(size_t(h[5]));
        for (auto& m : img) {
            std::memcpy(&m, p, 12);
            p += 12;
            const auto k = &m - img.data();
            if (k > 2 || (k < 2 && !direct)) image(m);
        }
        ops.resize(size_t(h[6]));
        std::memcpy(ops.data(), p, ops.size() * sizeof(Op));
        // The pyramid of a frame stays with its slot, so the older frame of a pair brings the one it got as the newer frame.
        twin.resize(img.size());
        std::vector<int> owner(img.size(), -1);
        for (size_t k = 0; k < twin.size(); ++k) twin[k] = int(k);
        owner[0] = 0, owner[1] = 1, twin[0] = 1, twin[1] = 0;
        std::vector<int> made[2];
        for (const auto& o : ops) {
            if (!o.type && o.out == 2) synth = &o;
            else if (!o.type && o.tex[0] < 2) first[o.tex[0]] = &o;
            const bool pyr = !o.type && o.ntex == 1 && owner[size_t(o.tex[0])] >= 0;
            side.push_back(pyr ? owner[size_t(o.tex[0])] : -1);
            if (!pyr) continue;
            owner[size_t(o.out)] = side.back();
            made[side.back()].push_back(o.out);
        }
        std::vector<bool> written(img.size());
        written[0] = written[1] = true;
        for (const auto& o : ops) {
            if (o.type) continue;
            for (int k = 0; k < o.ntex; ++k)
                if (!written[size_t(o.tex[k])] && std::find(kept.begin(), kept.end(), o.tex[k]) == kept.end()) kept.push_back(o.tex[k]);
            written[size_t(o.out)] = true;
        }
        if (!synth || !first[0] || !first[1] || made[0].size() != made[1].size()) DIE("bad plan");
        for (size_t k = 0; k < made[0].size(); ++k) twin[size_t(made[0][k])] = made[1][k], twin[size_t(made[1][k])] = made[0][k];

        for (int par = 0; par < 2; ++par)  // par = slot that holds the older frame
            for (const auto& o : ops) {
                if (o.type || &o == synth || (direct && o.tex[0] < 2)) {
                    sets[par].push_back(VK_NULL_HANDLE);
                    continue;
                }
                VkPipeline& pp = pipes.at(size_t(o.kernel));
                if (!pp) pp = pipeline(load(names[size_t(o.kernel)] + ".spv"), pl);
                sets[par].push_back(set(dsl, inputs(to, o, par), img.at(size_t(par ? twin.at(size_t(o.out)) : o.out)).view));
            }
    }

    void image(Img& m, bool drawn = false) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = m.fmt == 0 ? VK_FORMAT_R8G8B8A8_UNORM : m.fmt == 1 ? VK_FORMAT_R16_SFLOAT : m.fmt == 2 ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8_UINT;
        ci.extent = {uint32_t(m.w), uint32_t(m.h), 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (drawn) ci.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (m.fmt == 3) ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
        VK(vkCreateImage(dev, &ci, nullptr, &m.im));
        VkMemoryRequirements rq;
        vkGetImageMemoryRequirements(dev, m.im, &rq);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = rq.size;
        ai.memoryTypeIndex = memType(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkDeviceMemory mm;
        VK(vkAllocateMemory(dev, &ai, nullptr, &mm));
        VK(vkBindImageMemory(dev, m.im, mm, 0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = m.im;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = ci.format;
        vi.subresourceRange = RNG;
        VK(vkCreateImageView(dev, &vi, nullptr, &m.view));
    }

    // The import keeps a reference to the buffer. The system hands out a few buffers again and again, but makes new ones
    // when it changes how it composes the screen; kept forever, the old ones filled the memory within a game session
    // (a report from an Odin 3). So the ones not seen for longest are let go, all at once and seldom.
    static constexpr size_t EXT_KEEP = RING + 4, EXT_MAX = 2 * EXT_KEEP;

    Fence lastTake;  // set by ../live: the compare submission, which reads imported buffers too
    void forget() {
        // Wait only for submissions that can still read the buffers being let go:
        // the ring frames and the compare. vkDeviceWaitIdle also drained work that
        // cannot reference them (and stalled the frame path for its whole length).
        for (auto& f : ring)
            if (f.busy) reap(f);
        if (lastTake) wait(lastTake), lastTake.reset();
        std::vector<std::pair<uint64_t, AHardwareBuffer*>> age;
        for (const auto& [b, e] : ext) age.push_back({e.used, b});
        // The newest stay, and always the buffers the slots show: a duplicate capture refreshes only the older slot,
        // so on a still screen the newer one can be among the least recently seen (evict.hpp).
        AHardwareBuffer* shown[2]{};
        for (int k = 0; k < 2; ++k)
            if (pic[k]) AImage_getHardwareBuffer(pic[k].get(), &shown[k]);
        const std::vector<AHardwareBuffer*> drop = evict(std::move(age), shown, EXT_KEEP);
        for (AHardwareBuffer* b : drop) {
            Ext& e = ext.at(b);
            for (VkDescriptorSet s : e.ds)
                if (s) vkFreeDescriptorSets(dev, e.pool, 1, &s);
            vkDestroyImageView(dev, e.view, nullptr);
            vkDestroyImage(dev, e.im, nullptr);
            vkFreeMemory(dev, e.mem, nullptr);
            ext.erase(b);
        }
        LOG("let go of %zu old capture buffers, %zu kept", drop.size(), ext.size());
    }

    Ext& import(AHardwareBuffer* b) {
        const auto it = ext.find(b);
        if (it != ext.end()) return it->second.used = ++extClock, it->second;
        if (ext.size() >= EXT_MAX) forget();
        AHardwareBuffer_Desc d;
        AHardwareBuffer_describe(b, &d);
        LOG("new capture buffer %zu: %ux%u format %u usage %llx", ext.size() + 1, d.width, d.height, d.format, static_cast<unsigned long long>(d.usage));
        VkAndroidHardwareBufferFormatPropertiesANDROID fp{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
        VkAndroidHardwareBufferPropertiesANDROID bp{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
        bp.pNext = &fp;
        VK(ahbProps(dev, b, &bp));
        VkExternalFormatANDROID ef{VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID};
        const bool yuv = fp.format == VK_FORMAT_UNDEFINED;
        if (yuv) ef.externalFormat = fp.externalFormat;
        if (direct == yuv) DIE("capture format %d", int(fp.format));
        if (yuv && !ydsl) {
            const VkFilter lin = fp.formatFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_LINEAR_FILTER_BIT ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            VkSamplerYcbcrConversionCreateInfo yi{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO};
            yi.pNext = &ef;
            yi.ycbcrModel = fp.suggestedYcbcrModel;
            yi.ycbcrRange = fp.suggestedYcbcrRange;
            yi.components = fp.samplerYcbcrConversionComponents;
            yi.xChromaOffset = fp.suggestedXChromaOffset;
            yi.yChromaOffset = fp.suggestedYChromaOffset;
            yi.chromaFilter = lin;
            VK(vkCreateSamplerYcbcrConversion(dev, &yi, nullptr, &yconv));
            VkSamplerYcbcrConversionInfo yc{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
            yc.conversion = yconv;
            VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            s.pNext = &yc;
            s.magFilter = s.minFilter = lin;
            s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            VK(vkCreateSampler(dev, &s, nullptr, &ysmp));
            layouts(&ysmp, 1, 16, ydsl, ypl);
            ypipe = pipeline(load("yuv.spv"), ypl);
            LOG("input buffer %ux%u, model %d, range %d, filter %d", d.width, d.height, int(yi.ycbcrModel), int(yi.ycbcrRange), int(lin));
        }
        VkExternalMemoryImageCreateInfo em{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        em.pNext = &ef;
        em.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.pNext = &em;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = fp.format;
        ci.extent = {d.width, d.height, 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        Ext e{};  // ds: none yet
        e.used = ++extClock;
        VK(vkCreateImage(dev, &ci, nullptr, &e.im));
        VkImportAndroidHardwareBufferInfoANDROID im{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
        im.buffer = b;
        VkMemoryDedicatedAllocateInfo da{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        da.pNext = &im;
        da.image = e.im;
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.pNext = &da;
        ai.allocationSize = bp.allocationSize;
        ai.memoryTypeIndex = memType(bp.memoryTypeBits, 0);
        VK(vkAllocateMemory(dev, &ai, nullptr, &e.mem));  // keeps its own reference to the buffer
        VK(vkBindImageMemory(dev, e.im, e.mem, 0));
        VkSamplerYcbcrConversionInfo yc{VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO};
        yc.conversion = yconv;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        if (yuv) vi.pNext = &yc;
        vi.format = fp.format;
        vi.image = e.im;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.subresourceRange = RNG;
        VK(vkCreateImageView(dev, &vi, nullptr, &e.view));
        if (yuv) e.pool = dp;
        for (size_t k = 0; k < 2 && yuv; ++k)
            e.ds[k] = set(ydsl, {{ysmp, e.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}, img[k].view);
        return ext[b] = e;
    }

    // Build a swapchain on surf from what the surface offers, handing the retired one over as oldSwapchain.
    // The framebuffers/views/semaphores of the old one must already be gone (destroySwapchainViews).
    void buildSwapchain(VkSwapchainKHR old) {
        VkSurfaceCapabilitiesKHR c;
        VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, surf, &c));
        if (!(c.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) DIE("surface cannot be drawn into (usage %x)", c.supportedUsageFlags);
        // The render passes and framebuffer views are RGBA8, so the format is fixed; the colour space comes
        // from the surface's list, sRGB preferred. A lone UNDEFINED format means any format is accepted.
        const auto fmts = enumerate<VkSurfaceFormatKHR>(
            [this](uint32_t* n, VkSurfaceFormatKHR* f) { return vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surf, n, f); });
        const uint32_t nf = uint32_t(fmts.size());
        VkSurfaceFormatKHR fmt{VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
        for (const auto& f : fmts)
            if (f.format == VK_FORMAT_R8G8B8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                fmt = f;
                break;
            }
        if (fmt.format == VK_FORMAT_UNDEFINED)
            for (const auto& f : fmts)
                if (f.format == VK_FORMAT_R8G8B8A8_UNORM) {
                    fmt = f;
                    break;
                }
        if (fmt.format == VK_FORMAT_UNDEFINED && nf == 1 && fmts[0].format == VK_FORMAT_UNDEFINED)
            fmt = {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
        if (fmt.format == VK_FORMAT_UNDEFINED) DIE("surface has no VK_FORMAT_R8G8B8A8_UNORM format (%u offered)", nf);
        const auto modes = enumerate<VkPresentModeKHR>(
            [this](uint32_t* n, VkPresentModeKHR* m) { return vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surf, n, m); });
        if (modes.empty()) DIE("surface has no present mode");
        // FIFO is what timed presents are planned against; it is also the one mode every surface must offer.
        VkPresentModeKHR mode = modes[0];
        for (const VkPresentModeKHR want : {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), want) != modes.end()) {
                mode = want;
                break;
            }
        // currentExtent is the size the surface demands; only when it is undefined may the window size be
        // asked for, and then clamped to what the surface allows.
        ex = c.currentExtent;
        if (ex.width == 0xFFFFFFFFu || ex.height == 0xFFFFFFFFu) {
            const int w = ANativeWindow_getWidth(win), h = ANativeWindow_getHeight(win);
            if (w <= 0 || h <= 0) DIE("window size %dx%d", w, h);
            ex = {std::clamp(uint32_t(w), c.minImageExtent.width, c.maxImageExtent.width),
                  std::clamp(uint32_t(h), c.minImageExtent.height, c.maxImageExtent.height)};
        }
        if (!ex.width || !ex.height) DIE("surface extent %ux%u", ex.width, ex.height);
        VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        ci.surface = surf;
        ci.minImageCount = std::max(images, c.minImageCount);
        if (c.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, c.maxImageCount);
        ci.imageFormat = fmt.format;
        ci.imageColorSpace = fmt.colorSpace;
        // The panel of most devices stands upright. Drawn lying, every picture has to be turned by the display hardware, which has a
        // limit; past it the GPU puts the screen together. The system's own windows come turned already, and so do ours.
        // A surface that takes no unturned picture gets a turned one in any case.
        const bool plain = c.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        const VkSurfaceTransformFlagBitsKHR way = turns || !plain ? c.currentTransform : VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        turn = way == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ? 1 : way == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 2 : way == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 3 : 0;
        // Opened a second time the window may still say the turned size of the first (low latency mode goes back and forth).
        if (W != H && ex.width == uint32_t(H) && ex.height == uint32_t(W)) std::swap(ex.width, ex.height);
        if (turn & 1) std::swap(ex.width, ex.height);
        ci.imageExtent = ex;
        ci.imageArrayLayers = 1;
        // Drawn by a render pass. With STORAGE, to write it from a compute shader, the display hardware refuses the buffer
        // (seen on the Duo), and then the whole screen is composed on the GPU.
        ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ci.preTransform = turn || !plain ? way : VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;  // a mirrored screen, which nothing has: left to the system
        if (!(c.supportedTransforms & ci.preTransform)) DIE("no supported surface transform (%x)", c.supportedTransforms);
        ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        for (const VkCompositeAlphaFlagBitsKHR want : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                                       VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
            if (c.supportedCompositeAlpha & want) {
                ci.compositeAlpha = want;
                break;
            }
        if (!(c.supportedCompositeAlpha & ci.compositeAlpha)) DIE("no supported composite alpha (%x)", c.supportedCompositeAlpha);
        ci.presentMode = mode;
        ci.clipped = VK_TRUE;
        ci.oldSwapchain = old;
        VK(vkCreateSwapchainKHR(dev, &ci, nullptr, &sc));
        si = enumerate<VkImage>([this](uint32_t* n, VkImage* im) { return vkGetSwapchainImagesKHR(dev, sc, n, im); });
        const uint32_t n = uint32_t(si.size());
        if (!n) DIE("swapchain with no images");
        // WSI guarantees progress when at most n - minImageCount images are held before acquire.
        acquireLimit = n > c.minImageCount ? n - c.minImageCount + 1 : 1;
        done.resize(n);
        for (auto im : si) {
            fb.push_back(framebuffer(im, ex.width, ex.height));
            scViews.push_back(fbViews.back());
            // the tiles of the rate are those of the picture: only without scaling
            if (coarse && upright().width == uint32_t(W) && upright().height == uint32_t(H)) fbCoarse.push_back(framebuffer(im, ex.width, ex.height, true));
        }
        const VkSemaphoreCreateInfo sm{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (auto& s : done) VK(vkCreateSemaphore(dev, &sm, nullptr, &s));
        VkRefreshCycleDurationGOOGLE rc{};
        if (displayTiming && cycle(dev, sc, &rc) == VK_SUCCESS && rc.refreshDuration) refresh = rc.refreshDuration;
        std::printf("window: %ux%u, turned %d of %d\n", ex.width, ex.height, turn * 90, int(c.currentTransform));
        LOG("window %ux%u, turned %d, %u images, format %d, colour space %d, present mode %d, refresh %.3f ms",
            ex.width, ex.height, turn * 90, n, int(fmt.format), int(fmt.colorSpace), int(mode), double(refresh) / 1e6);
    }

    void destroySwapchainViews() {
        for (auto s : done) vkDestroySemaphore(dev, s, nullptr);
        for (auto f : fb) vkDestroyFramebuffer(dev, f, nullptr);
        for (auto f : fbCoarse) vkDestroyFramebuffer(dev, f, nullptr);
        for (auto v : scViews) vkDestroyImageView(dev, v, nullptr);
        fbViews.erase(std::remove_if(fbViews.begin(), fbViews.end(),
                                     [this](VkImageView v) { return std::find(scViews.begin(), scViews.end(), v) != scViews.end(); }),
                      fbViews.end());
        done.clear(), fb.clear(), fbCoarse.clear(), scViews.clear(), si.clear();
    }

    // The surface changed under us (OUT_OF_DATE). Only called with no image held, so no frame
    // still draws into or presents from the old swapchain. pid and phase carry over: present IDs must not
    // repeat, and the vsync phase of the same display is still the best knowledge there is.
    void recreateSwapchain() {
        if (!sc || !surf || !win) DIE("recreate with no window");
        LOG("recreating swapchain");
        vkDeviceWaitIdle(dev);
        for (auto& f : ring) reap(f);
        feedback();  // timings of the old swapchain are gone once it is destroyed
        const VkSwapchainKHR old = sc;
        destroySwapchainViews();
        buildSwapchain(old);
        vkDestroySwapchainKHR(dev, old, nullptr);
        stale.rebuilt();
    }

    void openWindow(ANativeWindow* window) {
        if (sc || surf) DIE("window already open");
        // Ask for the fastest common rate; on a slower panel the system clamps this.
        // (ANativeWindow cannot report the panel's modes, so there is nothing exact to ask for.)
        ANativeWindow_setFrameRate(window, 120, ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT);
        VkAndroidSurfaceCreateInfoKHR asi{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
        asi.window = window;
        VK(vkCreateAndroidSurfaceKHR(inst, &asi, nullptr, &surf));
        VkBool32 ok = VK_FALSE;
        VK(vkGetPhysicalDeviceSurfaceSupportKHR(pd, qf, surf, &ok));
        if (!ok) DIE("surface not supported");
        win = window;  // held images carry over: a frame prepared on the old window may still be presented
        stale.rebuilt();
        buildSwapchain(VK_NULL_HANDLE);
    }

    void closeWindow() {
        if (!sc) return;
        vkDeviceWaitIdle(dev);
        for (auto& f : ring) reap(f);
        destroySwapchainViews();
        vkDestroySwapchainKHR(dev, sc, nullptr);
        vkDestroySurfaceKHR(inst, surf, nullptr);
        sc = VK_NULL_HANDLE;
        surf = VK_NULL_HANDLE;
        win = nullptr;
        stale.rebuilt();
        phase = 0;
    }

    // The two spans between the three timestamps of a command buffer.
    void times(uint32_t set, double* ms) {
        uint64_t t[3];
        VK(vkGetQueryPoolResults(dev, qp, set * 3, 3, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        for (int k = 0; k < 2; ++k) ms[k] = double(t[k + 1] - t[k]) * double(tick) / 1e6;
    }

    void reap(Frame& f) {
        if (!f.busy) return;
        wait(f.fence);
        f.fence.reset();
        f.busy = false;
        for (auto& u : f.use) u.reset();
        double ms[2];
        times(uint32_t(&f - ring), ms);
        if (f.timed && !f.again) gpu.push_back(ms[0]);
        out[f.timed].push_back(ms[1]);
    }

    // Gives back the buffers of the frames that are done, without waiting. True if some are not.
    bool collect() {
        bool left = false;
        for (auto& f : ring) {
            if (!f.busy) continue;
            if (vkGetFenceStatus(dev, f.fence.get()) == VK_SUCCESS) reap(f);
            else left = true;
        }
        return left;
    }

    void clearImages(VkCommandBuffer cb) {
        const VkClearColorValue zero{};
        for (auto& m : img) {
            if (!m.im) continue;
            barrier(cb, m.im, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            vkCmdClearColorImage(cb, m.im, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &RNG);
        }
        fresh = false;
    }

    // Copies a decoded buffer into an RGBA8 input slot.
    void convert(VkCommandBuffer cb, AImage* input, size_t slot) {
        AHardwareBuffer* hb = nullptr;
        AImage_getHardwareBuffer(input, &hb);
        AHardwareBuffer_Desc d;
        AHardwareBuffer_describe(hb, &d);
        AImageCropRect cr{};
        AImage_getCropRect(input, &cr);
        Ext& e = import(hb);
        pyramid[slot] = false;
        barrier(cb, e.im, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_QUEUE_FAMILY_FOREIGN_EXT, qf);
        const float pc[4] = {float(cr.right > 0 ? cr.right : W) / float(d.width), float(cr.bottom > 0 ? cr.bottom : H) / float(d.height), float(W), float(H)};
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, ypipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, ypl, 0, 1, &e.ds[slot], 0, nullptr);
        vkCmdPushConstants(cb, ypl, STAGES, 0, 16, pc);
        vkCmdDispatch(cb, uint32_t(W + 7) / 8, uint32_t(H + 7) / 8, 1);
        barrier(cb, e.im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, qf, VK_QUEUE_FAMILY_FOREIGN_EXT);
        sync(cb);
    }

    // What goes to the GPU together. Every submission interrupts the game for a moment.
    struct Batch {
        std::vector<VkCommandBuffer> cb;
        std::vector<VkSemaphore> wait, signal;
        std::vector<VkPipelineStageFlags> at;
        Fence fence;
    } batch;

    Fence joined() {  // signals when the batch is done
        if (batch.fence) return batch.fence;
        VkFence f;
        if (idle.empty()) {
            const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            VK(vkCreateFence(dev, &fi, nullptr, &f));
        } else {
            f = idle.back();
            idle.pop_back();
        }
        return batch.fence = Fence(f, [this](VkFence x) {
            VK(vkResetFences(dev, 1, &x));
            idle.push_back(x);
        });
    }

    void submit() {
        if (batch.cb.empty()) return;
        VkSubmitInfo su{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        su.waitSemaphoreCount = uint32_t(batch.wait.size());
        su.pWaitSemaphores = batch.wait.data();
        su.pWaitDstStageMask = batch.at.data();
        su.commandBufferCount = uint32_t(batch.cb.size());
        su.pCommandBuffers = batch.cb.data();
        su.signalSemaphoreCount = uint32_t(batch.signal.size());
        su.pSignalSemaphores = batch.signal.data();
        VK(vkQueueSubmit(q, 1, &su, joined().get()));
        batch.cb.clear(), batch.wait.clear(), batch.signal.clear(), batch.at.clear();
        batch.fence.reset();
    }

    void wait(const Fence& f) {
        const VkFence x = f.get();
        VK(vkWaitForFences(dev, 1, &x, VK_TRUE, UINT64_MAX));
    }

    // Show the interpolated frame or the one in slot `cur` at the time plan() gives. `input` is converted into that slot first.
    // Left out when the window has no image for it (window()); `input` is then given back unconverted.
    void show(bool interp, AImage* input = nullptr) {
        Frame& f = ring[head];
        const uint32_t idx = window(f);
        if (idx == NO_IMAGE) {
            if (input) AImage_delete(input);
            return;
        }
        head = (head + 1) % RING;
        motion(f, input, interp);
        draw(f, idx);
        send(f, idx);
    }

    // The next window image for f, or NO_IMAGE when the swapchain went out of date while images of it are held: the
    // frame is to be left out, and the rebuild waits for the held images to be presented (stale.hpp).
    static constexpr uint32_t NO_IMAGE = UINT32_MAX;
    uint32_t window(Frame& f) {
        reap(f);
        if (!sc) DIE("acquire with no window");
        if (stale.rebuildNow()) recreateSwapchain();
        uint32_t idx;
        const int64_t deadline = now() + 2000000000ll;  // a stuck compositor should end the process, not hang it
        for (;;) {
            const VkResult ar = vkAcquireNextImageKHR(dev, sc, 50000000, f.acquired, VK_NULL_HANDLE, &idx);
            if (ar == VK_SUCCESS || ar == VK_SUBOPTIMAL_KHR) {
                stale.acquired();
                return idx;
            }
            if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
                if (!stale.outOfDate()) {
                    LOG("window out of date with %d images held: frame left out", stale.held);
                    return NO_IMAGE;
                }
                recreateSwapchain();
                if (now() > deadline) DIE("acquire keeps running out of date");
                continue;
            }
            if (ar != VK_TIMEOUT && ar != VK_NOT_READY) DIE("acquire %d", int(ar));
            if (now() > deadline) DIE("acquire timeout");
        }
    }

    // First half of a frame: everything that does not need the full pictures.
    void motion(Frame& f, AImage* input, bool interp) {
        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        VK(vkBeginCommandBuffer(f.cb, &bi));
        if (fresh) clearImages(f.cb);
        sync(f.cb, true);
        const uint32_t q0 = uint32_t(&f - ring) * 3;
        f.timed = interp;
        f.again = false;
        vkCmdResetQueryPool(f.cb, qp, q0, 3);
        vkCmdWriteTimestamp(f.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, q0);
        if (input) {
            convert(f.cb, input, size_t(cur));
            f.use[0] = own(input);
        }
        if (interp) {
            const auto& ds = sets[cur ^ 1];
            for (size_t k = 0; k < ops.size(); ++k) {
                const Op& o = ops[k];
                if (!ds[k] || (side[k] == 0 && pyramid[cur ^ 1])) continue;
                vkCmdBindPipeline(f.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipes[size_t(o.kernel)]);
                vkCmdBindDescriptorSets(f.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds[k], 0, nullptr);
                vkCmdPushConstants(f.cb, pl, STAGES, 0, 128, o.pc);
                vkCmdDispatch(f.cb, uint32_t(o.gx), uint32_t(o.gy), 1);
                if (o.barrier) sync(f.cb);
            }
        }
        vkCmdWriteTimestamp(f.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, q0 + 1);
        VK(vkEndCommandBuffer(f.cb));
    }

    // Second half: the picture, drawn into window image idx (or into `off`, to be copied; offCoarse: the same with the rate).
    void draw(Frame& f, uint32_t idx, VkFramebuffer off = VK_NULL_HANDLE, VkFramebuffer offCoarse = VK_NULL_HANDLE) {
        // T0, T1 = older, newer frame; T2, T3 = motion. A real frame is T0 alone.
        VkDescriptorImageInfo ii[NT];
        for (size_t k = 0; k < NT; ++k)
            ii[k] = {smp, k < 2 ? view[f.timed && !k ? cur ^ 1 : cur] : img[size_t(synth->tex[k])].view, direct && k < 2 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = f.ds;
        w.descriptorCount = NT;  // runs on into the bindings after the first
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = ii;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
        if (direct) f.use[0] = pic[0], f.use[1] = pic[1];

        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        VK(vkBeginCommandBuffer(f.render, &bi));
        sync(f.render, true);
        const int t = off ? 0 : turn;
        const VkExtent2D ext = off ? VkExtent2D{uint32_t(W), uint32_t(H)} : ex, full = off ? ext : upright();  // off is plan-sized, not window-sized
        const VkFramebuffer tiles = black || !f.timed || !fits(*synth) ? VK_NULL_HANDLE : off ? offCoarse : idx < fbCoarse.size() ? fbCoarse[idx] : VK_NULL_HANDLE;
        if (tiles) {
            const VkDescriptorImageInfo ri{VK_NULL_HANDLE, rate.view, VK_IMAGE_LAYOUT_GENERAL};
            w.dstBinding = NT;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w.pImageInfo = &ri;
            vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
            barrier(f.render, rate.im, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            vkCmdBindPipeline(f.render, VK_PIPELINE_BIND_POINT_COMPUTE, ratePipe);
            vkCmdBindDescriptorSets(f.render, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &f.ds, 0, nullptr);
            int32_t pc[32];
            std::copy(synth->pc, synth->pc + 32, pc);
            pc[12] = t;
            pc[13] = anyTime();
            if (anyTime()) std::memcpy(pc + 20, &when, 4);
            vkCmdPushConstants(f.render, pl, STAGES, 0, 128, pc);
            vkCmdDispatch(f.render, (ext.width + 8 * TILE - 1) / (8 * TILE), (ext.height + 8 * TILE - 1) / (8 * TILE), 1);
            barrier(f.render, rate.im, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR);
        }
        const double s = std::min(double(full.width) / W, double(full.height) / H);
        const int32_t vw = int32_t(W * s + .5), vh = int32_t(H * s + .5), x = (int32_t(full.width) - vw) / 2, y = (int32_t(full.height) - vh) / 2;
        VkRenderPassBeginInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        ri.renderPass = tiles ? off ? passCoarseOff : passCoarse : off ? passOff : pass;
        ri.framebuffer = tiles ? tiles : off ? off : fb[idx];
        ri.renderArea.extent = ext;
        vkCmdBeginRenderPass(f.render, &ri, VK_SUBPASS_CONTENTS_INLINE);
        std::vector<VkClearRect> rect;
        const auto clear = [&](float c) {
            const VkClearAttachment a{VK_IMAGE_ASPECT_COLOR_BIT, 0, {{{c, c, c, 1}}}};
            if (!rect.empty()) vkCmdClearAttachments(f.render, 1, &a, uint32_t(rect.size()), rect.data());
            rect.clear();
        };
        if (black || x || y) rect.push_back({{{0, 0}, ext}, 0, 1});
        clear(0);
        const VkRect2D sc2 = turned({{x, y}, {uint32_t(vw), uint32_t(vh)}}, full, t);
        const VkViewport vp{float(sc2.offset.x), float(sc2.offset.y), float(sc2.extent.width), float(sc2.extent.height), 0, 1};
        vkCmdSetViewport(f.render, 0, 1, &vp);  // also for a black picture: what is drawn above it needs them set
        vkCmdSetScissor(f.render, 0, 1, &sc2);
        if (!black) {
            vkCmdBindPipeline(f.render, VK_PIPELINE_BIND_POINT_GRAPHICS, tiles ? drawCoarse : f.timed ? (drawOwn && kernels[size_t(synth->kernel)] != "synth" ? drawOwn : drawMid) : drawReal);
            vkCmdBindDescriptorSets(f.render, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &f.ds, 0, nullptr);
            int32_t pc[32];
            std::copy(synth->pc, synth->pc + 32, pc);
            if (anyTime()) std::memcpy(pc + 20, &when, 4);
            vkCmdPushConstants(f.render, pl, STAGES, 0, 128, pc);
            vkCmdDraw(f.render, 3, 1, 0, uint32_t(t));
        }
        for (int k = 0; k < marks; ++k) rect.push_back({turned({{32 + 36 * k, 32}, {24, 24}}, full, t), 0, 1});
        if (bar) rect.push_back({turned({{32, 68}, {24, 8}}, full, t), 0, 1});
        clear(1);
        if (!off) above(f.render, tiles);
        vkCmdEndRenderPass(f.render);
        vkCmdWriteTimestamp(f.render, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, uint32_t(&f - ring) * 3 + 2);
        VK(vkEndCommandBuffer(f.render));
    }

    void send(Frame& f, uint32_t idx) {
        add(f, idx);
        submit();
        present(idx);
    }

    void add(Frame& f, uint32_t idx) {
        batch.cb.insert(batch.cb.end(), {f.cb, f.render});
        batch.wait.push_back(f.acquired);
        batch.at.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        batch.signal.push_back(done[idx]);
        f.fence = joined();
        f.busy = true;
        if (f.timed) pyramid[0] = pyramid[1] = true;
    }

    void present(uint32_t idx) {
        if (!sc) DIE("present with no window");
        // plan() keys its bookkeeping by the pid being presented, so it runs before pid moves on.
        // Without display timing there is no wanted time to give and no feedback to key, so the
        // present goes out untimed and blind() is called instead; pid still advances and never repeats.
        VkPresentTimeGOOGLE pt{pid, 0};
        if (displayTiming) pt.desiredPresentTime = uint64_t(plan());
        else blind();
        ++pid;
        const VkPresentTimesInfoGOOGLE ti{VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE, nullptr, 1, &pt};
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.pNext = displayTiming ? &ti : nullptr;
        pi.waitSemaphoreCount = pi.swapchainCount = 1;
        pi.pWaitSemaphores = &done[idx];
        pi.pSwapchains = &sc;
        pi.pImageIndices = &idx;
        const VkResult pres = vkQueuePresentKHR(q, &pi);
        const bool rebuild = stale.presented(pres == VK_ERROR_OUT_OF_DATE_KHR);
        // SUBOPTIMAL is no reason to rebuild: Android answers it to every present whose swapchain is not turned like the panel
        // (libvulkan swapchain.cpp). Ours is not without `turns`, and no longer after the device was turned upside down, but then
        // the picture is still right and only needs a flip, which costs the display hardware nothing.
        if (pres != VK_ERROR_OUT_OF_DATE_KHR && pres != VK_SUCCESS && pres != VK_SUBOPTIMAL_KHR) DIE("present %d", int(pres));
        sentAt = now();
        feedback();
        if (rebuild) recreateSwapchain();
    }

    static double pct(std::vector<double> v, double p) {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        return v[size_t(p * double(v.size() - 1) + .5)];
    }

    void feedback() {
        if (!displayTiming || !past || !sc) return;
        uint32_t n = 0;
        if (past(dev, sc, &n, nullptr) != VK_SUCCESS) return;
        std::vector<VkPastPresentationTimingGOOGLE> t(n);
        if (n) {
            const uint32_t cap = n;
            past(dev, sc, &n, t.data());
            n = std::min(n, cap);  // more timings may have landed between the two calls
        }
        for (uint32_t k = 0; k < n; ++k) {
            phase = int64_t(t[k].actualPresentTime);
            shown(t[k].presentID, phase);
        }
    }

    // Nearest time that sits half a refresh before a vsync, so that jitter cannot flip the vsync.
    int64_t snap(int64_t t) const { return t - off(t); }
    int64_t off(int64_t t) const {
        if (!phase) return 0;
        const int64_t r = int64_t(refresh);
        int64_t err = ((t - (phase - r / 2)) % r + r) % r;
        if (err > r / 2) err -= r;
        return err;
    }
};
}  // namespace
