#pragma once
// Duo shell experiment only. External QNN adapter and driver-specific AHB handle required.
#include "npu_dispatch.h"
#include "npu_tail.h"
#include <dlfcn.h>
#include <sys/mman.h>
#include <thread>
#include <chrono>
extern "C" int setup(int, int), bind_ahb(int, void *, int, void **), execute_shared(void *, void *),
    release_ahb(void *);
extern "C" void finish();
namespace {
using Gpu = Engine;
struct Buffer {
    VkBuffer b{};
    VkDeviceMemory m{};
};
void die(const char *msg) { DIE("trial %s", msg); }
void vk(VkResult r, const char *msg) {
    if (r != VK_SUCCESS)
        DIE("trial %s %d", msg, (int)r);
}
constexpr int W = 160, H = 90, N = W * H * 4;
struct Shared {
    Buffer r;
    AHardwareBuffer *a{};
    void *map{}, *handle{};
    void init(Gpu &g, int out) {
        AHardwareBuffer_Desc d{};
        d.width = (N + 4095) & ~4095;
        d.height = d.layers = 1;
        d.format = AHARDWAREBUFFER_FORMAT_BLOB;
        d.usage = AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER | AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN |
                  AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN;
        if (AHardwareBuffer_allocate(&d, &a))
            die("alloc");
        auto fn = (const int *(*)(AHardwareBuffer *))dlsym(RTLD_DEFAULT, "AHardwareBuffer_getNativeHandle");
        if (!fn)
            die("nativeHandle");
        auto nh = fn(a);
        if (!nh)
            die("nativeHandle");
        printf("numFds=%d\n", nh[1]);
        if (nh[1] < 1)
            die("no fd");
        int fd = nh[3];
        char path[80], target[128] = {};
        snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
        readlink(path, target, 127);
        printf("first fd %s\n", target);
        if (!strstr(target, "dmabuf"))
            die("unsupported fd");
        map = mmap(nullptr, d.width, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (map == MAP_FAILED)
            die("map");
        auto prop = (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)vkGetDeviceProcAddr(
            g.dev, "vkGetAndroidHardwareBufferPropertiesANDROID");
        VkAndroidHardwareBufferPropertiesANDROID p{
            VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
        if (!prop)
            die("AHB unavailable");
        vk(prop(g.dev, a, &p), "props");
        VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
        ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &ext};
        b.size = N;
        b.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                  VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        vk(vkCreateBuffer(g.dev, &b, nullptr, &r.b), "buffer");
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(g.dev, r.b, &req);
        VkImportAndroidHardwareBufferInfoANDROID im{
            VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
        im.buffer = a;
        VkMemoryAllocateInfo m{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &im};
        m.allocationSize = p.allocationSize;
        m.memoryTypeIndex = g.memType(p.memoryTypeBits & req.memoryTypeBits, 0);
        vk(vkAllocateMemory(g.dev, &m, nullptr, &r.m), "import");
        vk(vkBindBufferMemory(g.dev, r.b, r.m, 0), "bind");
        if (bind_ahb(fd, map, out, &handle))
            die("QNN register");
    }
    void owner(Gpu &g, VkCommandBuffer cb, bool acquire) {
        VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : g.qf;
        b.dstQueueFamilyIndex = acquire ? g.qf : VK_QUEUE_FAMILY_FOREIGN_EXT;
        b.srcAccessMask = acquire ? 0 : VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT;
        b.dstAccessMask = acquire ? VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT : 0;
        b.buffer = r.b;
        b.size = N;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,
                             nullptr, 1, &b, 0, nullptr);
    }
    void close(Gpu &g) {
        if (release_ahb(handle))
            die("unreg");
        vkDestroyBuffer(g.dev, r.b, 0);
        vkFreeMemory(g.dev, r.m, 0);
        munmap(map, (N + 4095) & ~4095);
        AHardwareBuffer_release(a);
    }
};
} // namespace

namespace {
struct Trial {
    Engine &g;
    int variant, delay;
    Shared x[3], y[3];
    VkFence ready[3]{}, motion{};
    VkCommandBuffer pre[3]{}, read[3]{};
    VkDescriptorSet sets[3]{};
    VkDescriptorSetLayout dsl{};
    VkDescriptorPool pool{};
    VkPipelineLayout layout{};
    VkPipeline feature{}, check{};
    Buffer sink{};
    PFN_vkGetFenceFdKHR exportFd;
    std::unique_ptr<NpuWorker> worker;
    std::unique_ptr<NpuDeadline> policy;
    NpuDeadline::Optional ticket;
    uint64_t frame = 0;
    struct Retire {
        Fence fence;
        FrameRing::Ticket ticket;
    };
    std::vector<Retire> retired;
    bool sent = false;
    Trial(Engine &e, int v) : g(e), variant(v), delay(getenv("DELAY") ? atoi(getenv("DELAY")) : 0) {
        if (setup(160, 90))
            die("setup");
        auto dev = g.dev;
        ALooper_prepare(0);
        exportFd = (PFN_vkGetFenceFdKHR)vkGetDeviceProcAddr(dev, "vkGetFenceFdKHR");
        VkExportFenceCreateInfo ex{VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO};
        ex.handleTypes = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, &ex};
        VK(vkCreateFence(dev, &fi, nullptr, &motion));
        fi.pNext = nullptr;
        VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bc.size = N;
        bc.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VK(vkCreateBuffer(dev, &bc, nullptr, &sink.b));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev, sink.b, &req);
        VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ma.allocationSize = req.size;
        ma.memoryTypeIndex = g.memType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkAllocateMemory(dev, &ma, nullptr, &sink.m));
        VK(vkBindBufferMemory(dev, sink.b, sink.m, 0));
        VkDescriptorSetLayoutBinding b[5]{};
        for (unsigned i = 0; i < 5; i++)
            b[i] = {i < 2 ? i : i + 3,
                    i < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                    VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        di.bindingCount = 5;
        di.pBindings = b;

        VK(vkCreateDescriptorSetLayout(dev, &di, nullptr, &dsl));
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = 1;
        li.pSetLayouts = &dsl;
        VK(vkCreatePipelineLayout(dev, &li, nullptr, &layout));
        feature = g.pipeline(g.load("early.spv"), layout);
        check = g.pipeline(g.load("check.spv"), layout);
        VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6},
                                        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 9}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 3;
        pi.poolSizeCount = 2;
        pi.pPoolSizes = sizes;

        VK(vkCreateDescriptorPool(dev, &pi, nullptr, &pool));
        NpuDispatch dispatch{dev, {}, execute_shared};
        for (int k = 0; k < 3; k++) {
            x[k].init(g, 0);
            y[k].init(g, 1);
            VK(vkCreateFence(dev, &fi, nullptr, &ready[k]));
            dispatch.slots[k] = {ready[k], x[k].handle, y[k].handle};
            VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ca.commandPool = g.pool;
            ca.commandBufferCount = 1;
            VK(vkAllocateCommandBuffers(dev, &ca, &pre[k]));
            VK(vkAllocateCommandBuffers(dev, &ca, &read[k]));
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = pool;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &dsl;
            VK(vkAllocateDescriptorSets(dev, &ai, &sets[k]));
            VkDescriptorBufferInfo buf[] = {{x[k].r.b, 0, N}, {y[k].r.b, 0, N}, {sink.b, 0, N}};
            VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            wr.dstSet = sets[k];
            wr.dstBinding = 5;
            wr.descriptorCount = 3;
            wr.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            wr.pBufferInfo = buf;
            vkUpdateDescriptorSets(dev, 1, &wr, 0, nullptr);
        }
        worker = std::make_unique<NpuWorker>([this, dispatch](FrameRing::Ticket t) {
            if (delay)
                std::this_thread::sleep_for(std::chrono::microseconds(delay));
            return dispatch(t);
        });
        policy = std::make_unique<NpuDeadline>(*worker);
    }
    void start(bool valid) {
        ++frame;
        sent = false;
        ticket.reset();
        for (auto i = retired.begin(); i != retired.end();) {
            if (vkGetFenceStatus(g.dev, i->fence.get()) == VK_SUCCESS) {
                if (!policy->retire(i->ticket))
                    die("retire");
                i = retired.erase(i);
            } else
                ++i;
        }
        if (valid)
            ticket = policy->begin(frame);
    }
    void bind(VkCommandBuffer cb, int k, VkPipeline p) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[k], 0, nullptr);
    }
    void launch(int newest, VkSemaphore wait) {
        int k = ticket->slot;
        auto cb = pre[k];
        VkDescriptorImageInfo ii[] = {{g.smp, g.view[newest ^ 1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                      {g.smp, g.view[newest], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet = sets[k];
        wr.descriptorCount = 2;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = ii;
        vkUpdateDescriptorSets(g.dev, 1, &wr, 0, nullptr);
        x[k].owner(g, cb, true);
        bind(cb, k, feature);
        vkCmdDispatch(cb, 20, 12, 1);
        x[k].owner(g, cb, false);
        VK(vkEndCommandBuffer(cb));
        VK(vkResetFences(g.dev, 1, &ready[k]));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        if (wait) {
            si.waitSemaphoreCount = 1;
            si.pWaitSemaphores = &wait;
            si.pWaitDstStageMask = &stage;
        }
        VK(vkQueueSubmit(g.q, 1, &si, ready[k]));
        sent = policy->submit(*ticket);
        if (!sent)
            retired.push_back({g.joined(), *ticket});
    }
    void motionDone(Frame &f) {
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &f.cb;
        VK(vkQueueSubmit(g.q, 1, &si, motion));
        bool completed = false;
        NpuDeadline::Optional selected;
        auto tail = [&](NpuDeadline::Optional result) {
            selected = result;
            completed = true;
        };
        NpuTail event(
            *policy, frame, [](void *p, NpuDeadline::Optional t) { (*static_cast<decltype(tail) *>(p))(t); },
            &tail);
        if (!event.afterMotion(g.dev, motion, exportFd))
            die("unsupported motion fence export");
        while (!completed) {
            int rc = ALooper_pollOnce(1000, nullptr, nullptr, nullptr);
            if (rc == ALOOPER_POLL_ERROR || rc == ALOOPER_POLL_TIMEOUT)
                die("loop");
        }
        if (policy->faulted())
            die("fault");
        if (selected) {
            if (!ticket || ticket->serial != selected->serial)
                die("stale");
            int k = selected->slot;
            auto cb = read[k];
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            VK(vkBeginCommandBuffer(cb, &bi));
            g.sync(cb, true);
            y[k].owner(g, cb, true);
            bind(cb, k, check);
            vkCmdDispatch(cb, 225, 1, 1);
            y[k].owner(g, cb, false);
            VK(vkEndCommandBuffer(cb));
            g.batch.cb.push_back(cb);
            retired.push_back({g.joined(), *selected});
        }
        printf("NPU %lld %d %d\n", (long long)now(), sent, !!selected);
    }
    void stop() {
        worker->stop();
        VK(vkDeviceWaitIdle(g.dev));
        retired.clear();
        vkFreeCommandBuffers(g.dev, g.pool, 3, pre);
        vkFreeCommandBuffers(g.dev, g.pool, 3, read);
        vkDestroyDescriptorPool(g.dev, pool, nullptr);
        vkDestroyPipeline(g.dev, feature, nullptr);
        vkDestroyPipeline(g.dev, check, nullptr);
        vkDestroyPipelineLayout(g.dev, layout, nullptr);
        vkDestroyDescriptorSetLayout(g.dev, dsl, nullptr);
        vkDestroyBuffer(g.dev, sink.b, nullptr);
        vkFreeMemory(g.dev, sink.m, nullptr);
        vkDestroyFence(g.dev, motion, nullptr);
        for (auto fence : ready)
            vkDestroyFence(g.dev, fence, nullptr);
        for (int k = 0; k < 3; k++) {
            x[k].close(g);
            y[k].close(g);
        }
        finish();
    }
};
} // namespace
