// Live interpolation of whatever is on the screen. Loaded by Live.java inside an adb shell process.
// screen mirror (AHardwareBuffer) -> Engine -> overlay layer that the mirror does not see
#define FG_TAG "fglive"
#include "../engine/engine.hpp"
#include "ease.hpp"
#include "latency.hpp"
#include "blink.hpp"
#include "even.hpp"
#include "pace.hpp"
#include "rest.hpp"
#include "sift.hpp"

#include <android/native_window_jni.h>
#include <jni.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/prctl.h>
#include <sys/resource.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>

namespace {
std::vector<uint8_t> file(const std::string& n) {
    FILE* f = std::fopen(n.c_str(), "rb");
    if (!f) DIE("missing %s", n.c_str());
    std::fseek(f, 0, SEEK_END);
    std::vector<uint8_t> d(size_t(std::ftell(f)));
    std::rewind(f);
    if (std::fread(d.data(), 1, d.size(), f) != d.size()) DIE("short %s", n.c_str());
    std::fclose(f);
    return d;
}

struct Shot { int64_t due, stamp, submitted; bool real; int lead; bool tight, dense, immediate; float when; };

struct Live : Engine {
    AImageReader* reader = nullptr;
    std::atomic<int> pending{0};
    const int bell = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);  // rings for every capture
    const bool flip = std::getenv("FG_FLIP");  // change between the two plans every second, for tests
    Ease ease;   // normal or light motion search
    Work spare;  // the plan not in use
    bool seed = false;  // the newest frame has no brightness in the images of this plan yet
    static constexpr int EARLY = 2;  // up to this lead, frames are sent before the capture is checked
    const bool bfi = std::getenv("FG_BFI") != nullptr;  // black pictures where the interpolated ones would go; nothing is searched
    const bool lowLatency = !bfi && std::getenv("FG_LOW_LATENCY") != nullptr;  // its FIFO presents are planned for interpolation
    Latency latency;
    bool immediate = false;
    int fifoFrames = 0, fifoGaps = 0, fifoMisses = 0;
    bool lastImmediate = false;
    ANativeWindow* outputWindow = nullptr;
    ANativeWindow* immediateWindow = nullptr;
    std::function<ANativeWindow*(bool)> latencySurface;
    Pace pace;            // its lead: refreshes between the capture timestamp and the first frame made from it
    const bool noRest = std::getenv("FG_NOREST");
    const bool quiet = std::getenv("FG_NOMARKS");  // no white squares
    const bool fps = std::getenv("FG_FPS");  // one line per second: frames in and out
    int fpsIn = 0, fpsOut = 0;
    int64_t fpsStart = 0;
    std::atomic<int64_t> cycleNow{0};  // the refresh of the screen has changed to this (ns)
    const bool more = std::getenv("FG_MORE");  // a picture for every refresh from a game at 30 to 45 fps (needs the finer plan)
    const double moreMs = more && std::atof(std::getenv("FG_MORE")) > 1 ? std::atof(std::getenv("FG_MORE")) : 37.5;  // FG_MORE=<ms>: games down to this beat, for tests
    static constexpr double MOST = 6.5;  // no more pictures than the ring of frames has room for
    Blink blink;  // with BFI: whether the game is steady enough for black pictures
    Even even;  // which of the refreshes after the lead
    Rest rest;
    // With something new in every refresh no refresh is free: once the system has skipped one, all frames after it are late,
    // too. Leaving out an interpolated frame can end that, but not always (Mario Kart in Skull: never). Then it is tried less
    // and less often: late by the same 8 ms all the time is no judder, missing frames are.
    static constexpr int SLOW = 4;  // so many late in a row
    int slow = 0;
    int64_t leftAt = 0, leavePause = Pace::SEC;
    uint32_t caught = 0;  // frames before this id were planned before that
    int eased = 0;  // changes between the plans
    int hidden = 0;  // pictures to send before the overlay is shown again
    std::function<void(bool overlay, bool mirror)> layers;
    bool bypass = false;  // show captured frames only (to measure the path itself)
    int64_t target = 0, stamp = 0, lastDue = 0, seenAt = 0;
    bool real = false;
    int64_t pairSpan = 0;
    bool dense = false;
    std::map<uint32_t, Shot> shots;
    std::map<int, int> inGaps, outGaps;
    std::vector<double> got, arrive, sent, check, latReal, latMid;  // got: capture in our hands, arrive: copied and compared, sent: shown unseen
    int64_t lastShown = 0, windowStart = 0;
    uint32_t lastId = 0;
    bool trace = false;
    Sift sift;  // which changes are new pictures
    // Where in a refresh the captures are stamped differs between devices. Right at the refresh (a Lenovo tablet) is right
    // between two times snap() can choose, and every fifth frame went to the other one. Then all are planned a little earlier.
    int64_t tilt = 0;
    void level(int64_t s, int64_t r) {
        const int64_t e = off(s + tilt);
        if (std::abs(e) < r * 3 / 10) return;
        tilt -= e > 0 ? e : r + e;
        if (tilt <= -r) tilt += r;
    }
    int worse = 0;  // shown later than the frame before, measured from what each asked for
    int64_t lastOff = 0;
    int same = 0, frames = 0, made = 0, late = 0, lost = 0, skipped = 0, wasted = 0, count = 0, dropped = 0;

    // FG_RECORD=<file>: keep clips of CLIP frames with strong motion, RGBA, for the PC tools in ../motion
    static constexpr int CLIP = 17, CLIPS = 3;
    std::string record;
    uint8_t* recMap = nullptr;
    VkBuffer recBuf = VK_NULL_HANDLE;
    std::vector<std::vector<uint8_t>> clip;
    int clips = 0;

    // What the window would show, as RGBA in a buffer.
    Img offImg{0, 0, 0};
    VkFramebuffer offFb = VK_NULL_HANDLE, offCoarse = VK_NULL_HANDLE;
    void picture(bool interp, VkBuffer to, VkDeviceSize at) {
        if (!offFb) {
            offImg.w = W, offImg.h = H;
            image(offImg, true);
            offFb = framebuffer(offImg.im, uint32_t(W), uint32_t(H));
            if (coarse) offCoarse = framebuffer(offImg.im, uint32_t(W), uint32_t(H), true);
        }
        Frame& f = ring[head];
        reap(f);
        marks = 0;
        motion(f, nullptr, false);
        f.timed = interp;
        draw(f, 0, offFb, offCoarse);
        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(ccb, &bi));
        const VkBufferImageCopy c{at, 0, 0, LAY, {0, 0, 0}, {uint32_t(W), uint32_t(H), 1}};
        vkCmdCopyImageToBuffer(ccb, offImg.im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, 1, &c);
        VK(vkEndCommandBuffer(ccb));
        batch.cb = {f.cb, f.render, ccb};
        const Fence all = joined();
        submit();
        wait(all);
        for (auto& u : f.use) u.reset();
    }

    void keepFrame(bool moving) {  // called with the new frame in slot cur
        if (clips == CLIPS) return;
        if (!moving) {
            clip.clear();
            return;
        }
        const size_t px = size_t(W) * size_t(H) * 4;
        if (!recMap) {
            void* m;
            recBuf = hostBuffer(px, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &m);
            recMap = static_cast<uint8_t*>(m);
        }
        picture(false, recBuf, 0);
        clip.emplace_back(recMap, recMap + px);
        if (clip.size() < CLIP) return;
        FILE* f = std::fopen((record + std::to_string(clips) + ".rgba").c_str(), "wb");
        for (const auto& x : clip)
            if (!f || std::fwrite(x.data(), 1, px, f) != px) DIE("record");
        std::fclose(f);
        clip.clear();
        std::printf("recorded clip %d\n", clips++);
        std::fflush(stdout);
    }

    // first step of the plan for a new capture, with the duplicate check (take.comp)
    VkDescriptorSetLayout cdsl;
    VkPipelineLayout cpl;
    VkPipeline cpipe[2]{};  // makes the brightness alone, or the matching picture of the finer plan
    bool grouped;           // the GPU can add up over a group of threads
    VkCommandBuffer ccb, cutCb, clearCb;  // compare, scene-cut flag copy, history clear: each reused only after its fence
    Fence cfence, cutFence, clearFence;
    bool cutPending = false, clearPending = false;  // a flag copy / history clear is submitted and not yet waited for
    VkBuffer cutBuf = VK_NULL_HANDLE;
    uint16_t* cutFlag = nullptr;  // first texel of the cut image, copied here: x is the scene-cut flag, a half
    VkSemaphore drawn;  // the system has finished drawing the capture
    PFN_vkImportSemaphoreFdKHR importFd = nullptr;
    uint32_t* changed;
    VkBuffer count4;
    VkDescriptorPool cdp;
    uint32_t cells() const { return uint32_t(first[0]->pc[0] * first[0]->pc[1]); }

    VkBuffer hostBuffer(VkDeviceSize size, VkBufferUsageFlags use, void** map) {
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = size;
        bi.usage = use;
        VkBuffer b;
        VK(vkCreateBuffer(dev, &bi, nullptr, &b));
        VkMemoryRequirements rq;
        vkGetBufferMemoryRequirements(dev, b, &rq);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = rq.size;
        ai.memoryTypeIndex = memType(rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkDeviceMemory m;
        VK(vkAllocateMemory(dev, &ai, nullptr, &m));
        VK(vkBindBufferMemory(dev, b, m, 0));
        VK(vkMapMemory(dev, m, 0, VK_WHOLE_SIZE, 0, map));
        return b;
    }

    void initCompare() {
        VkDescriptorSetLayoutBinding b[4];
        for (uint32_t k = 0; k < 4; ++k)
            b[k] = {k < 3 ? k : NT, k < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : k < 3 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 4;
        li.pBindings = b;
        VK(vkCreateDescriptorSetLayout(dev, &li, nullptr, &cdsl));
        const VkPushConstantRange r{VK_SHADER_STAGE_COMPUTE_BIT, 0, 32};
        VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pi.setLayoutCount = pi.pushConstantRangeCount = 1;
        pi.pSetLayouts = &cdsl;
        pi.pPushConstantRanges = &r;
        VK(vkCreatePipelineLayout(dev, &pi, nullptr, &cpl));
        VkPhysicalDeviceSubgroupProperties sg{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sg, {}};
        vkGetPhysicalDeviceProperties2(pd, &p2);
        grouped = sg.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT && sg.supportedOperations & VK_SUBGROUP_FEATURE_ARITHMETIC_BIT && !std::getenv("FG_PLAIN");
        // Two sets per imported buffer per plan (EXT_MAX buffers): sized past that sum.
        const VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 512}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 256}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 256}};
        VkDescriptorPoolCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        di.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;  // see Engine::forget()
        di.maxSets = 256;
        di.poolSizeCount = 3;
        di.pPoolSizes = ps;
        VK(vkCreateDescriptorPool(dev, &di, nullptr, &cdp));
        void* map;
        count4 = hostBuffer(4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, &map);
        changed = static_cast<uint32_t*>(map);
        void* cutMap;
        cutBuf = hostBuffer(8, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &cutMap);  // one RGBA16F texel
        cutFlag = static_cast<uint16_t*>(cutMap);
        *cutFlag = 0;
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool = pool;
        ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ca.commandBufferCount = 3;
        VkCommandBuffer cbs[3];
        VK(vkAllocateCommandBuffers(dev, &ca, cbs));
        ccb = cbs[0], cutCb = cbs[1], clearCb = cbs[2];
        const VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(dev, &si, nullptr, &drawn));
        if (fences && !std::getenv("FG_CPUWAIT")) importFd = PFN_vkImportSemaphoreFdKHR(vkGetDeviceProcAddr(dev, "vkImportSemaphoreFdKHR"));
    }

    // The frame rate window is part of our own picture while that is shown. As a layer of its own, with something new every
    // second, it made a Xiaomi tablet flash black. Pixels come from Live.java; each text gets the next place in the buffer,
    // so frames under way keep theirs (a new text comes once a second).
    static constexpr int64_t STILL = 300000000;  // so long without a frame
    static constexpr int HUDS = 8, HUD_MAX = 512 * 256;
    struct Hud {
        int x = 0, y = 0, w = 0, h = 0, slot = 0;
    } hud;
    std::mutex hudLock;
    std::atomic<bool> hudNew{false};  // not in any frame yet
    uint8_t* hudMap = nullptr;
    VkDescriptorSet hudSet;
    VkPipelineLayout hudPl = VK_NULL_HANDLE;
    VkPipeline hudPipe[2]{};

    void initHud() {
        const VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 1;
        li.pBindings = &b;
        VkDescriptorSetLayout l;
        VK(vkCreateDescriptorSetLayout(dev, &li, nullptr, &l));
        const VkPushConstantRange r{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
        VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pi.setLayoutCount = pi.pushConstantRangeCount = 1;
        pi.pSetLayouts = &l;
        pi.pPushConstantRanges = &r;
        VK(vkCreatePipelineLayout(dev, &pi, nullptr, &hudPl));
        void* map;
        const VkBuffer px = hostBuffer(VkDeviceSize(HUDS) * HUD_MAX * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &map);
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sa.descriptorPool = cdp;
        sa.descriptorSetCount = 1;
        sa.pSetLayouts = &l;
        VK(vkAllocateDescriptorSets(dev, &sa, &hudSet));
        const VkDescriptorBufferInfo bi{px, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = hudSet;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w.pBufferInfo = &bi;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
        hudPipe[0] = drawing("hud.spv", false, hudPl);
        if (coarse) hudPipe[1] = drawing("hud.spv", true, hudPl);
        hudMap = static_cast<uint8_t*>(map);
    }

    // Any thread. px: new pixels, or null if only the place changes. w = 0: no window.
    void setHud(const void* px, int x, int y, int w, int h) {
        const std::lock_guard<std::mutex> g(hudLock);
        const int slot = px ? (hud.slot + 1) % HUDS : hud.slot;
        if (px) std::memcpy(hudMap + size_t(slot) * HUD_MAX * 4, px, size_t(w) * size_t(h) * 4);
        if (px || x != hud.x || y != hud.y || w != hud.w) hudNew = true;
        hud = {x, y, w, h, slot};
    }

    void above(VkCommandBuffer cb, bool tiles) override {
        Hud u;
        {
            const std::lock_guard<std::mutex> g(hudLock);
            u = hud;
            hudNew = false;
        }
        const VkExtent2D full = upright();
        const int fw = int(full.width), fh = int(full.height), x0 = std::max(u.x, 0), y0 = std::max(u.y, 0), x1 = std::min(u.x + u.w, fw), y1 = std::min(u.y + u.h, fh);
        if (u.w <= 0 || x1 <= x0 || y1 <= y0) return;
        const VkRect2D cut = turned({{x0, y0}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}}, full, turn);
        // Which pixel of the frame rate window belongs to the first one of the image, and how that changes to the right and down.
        const int px = turn >= 2 ? fw - 1 : 0, py = turn == 1 || turn == 2 ? fh - 1 : 0;
        const int right = turn == 1 ? -u.w : turn == 2 ? -1 : turn == 3 ? u.w : 1, down = turn == 1 ? 1 : turn == 2 ? -u.w : turn == 3 ? -1 : u.w;
        const int32_t pc[4] = {u.slot * HUD_MAX + (py - u.y) * u.w + px - u.x, right, down, 0};
        vkCmdSetScissor(cb, 0, 1, &cut);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, hudPipe[tiles]);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, hudPl, 0, 1, &hudSet, 0, nullptr);
        vkCmdPushConstants(cb, hudPl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
    }

    // The newest capture. Not AImageReader_acquireLatestImageAsync: when several are waiting it hands out a fence it has
    // already closed, and using that number later hits whatever file got it next, at worst the GPU itself.
    bool latest(AImage** in, int* fd) {
        AImage* a;
        int f;
        while (a = nullptr, f = -1, AImageReader_acquireNextImageAsync(reader, &a, &f) == AMEDIA_OK) {
            if (*in) AImage_delete(*in);
            if (*fd >= 0) close(*fd);
            *in = a;
            *fd = f;
        }
        return *in;
    }

    VkDescriptorSet setFor(Ext& e, size_t slot) {
        VkDescriptorSet& ds = e.ds[slot + 2 * size_t(id)];
        if (ds) return ds;
        e.pool = cdp;
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sa.descriptorPool = cdp;
        sa.descriptorSetCount = 1;
        sa.pSetLayouts = &cdsl;
        VK(vkAllocateDescriptorSets(dev, &sa, &ds));
        const VkDescriptorBufferInfo bi{count4, 0, 4};
        const VkDescriptorImageInfo ii[3] = {{smp, e.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                             {smp, img[size_t(first[slot ^ 1]->out)].view, VK_IMAGE_LAYOUT_GENERAL},
                                             {VK_NULL_HANDLE, img[size_t(first[slot]->out)].view, VK_IMAGE_LAYOUT_GENERAL}};
        VkWriteDescriptorSet w[4];
        for (uint32_t k = 0; k < 4; ++k) {
            w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[k].dstSet = ds;
            w[k].dstBinding = k < 3 ? k : NT;
            w[k].descriptorCount = 1;
            w[k].descriptorType = k < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : k < 3 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[k].pImageInfo = k < 2 ? &ii[k] : k < 3 ? nullptr : &ii[2];
            w[k].pBufferInfo = k == 2 ? &bi : nullptr;
        }
        vkUpdateDescriptorSets(dev, 4, w, 0, nullptr);
        return ds;
    }

    // Puts the capture in the place of the older frame, makes its brightness at analysis size and counts where that differs
    // from the newest frame. The capture itself is not copied: it stays ours until no frame shows it any more.
    // `fd`: signals when the capture is drawn, -1 if it is.
    Pic old;  // the one it replaces
    Ext* behind[2]{};
    void take(AImage* in, int fd) {
        const size_t slot = size_t(cur ^ 1);
        AHardwareBuffer* hb = nullptr;
        AImage_getHardwareBuffer(in, &hb);
        Ext& e = import(hb);
        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        VK(vkBeginCommandBuffer(ccb, &bi));
        if (fresh) clearImages(ccb);
        constexpr uint32_t q0 = (RING + 1) * 3;
        vkCmdResetQueryPool(ccb, qp, q0, 3);
        vkCmdWriteTimestamp(ccb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, q0);
        sync(ccb, true);
        if (behind[slot]) barrier(ccb, behind[slot]->im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, qf, VK_QUEUE_FAMILY_FOREIGN_EXT);
        barrier(ccb, e.im, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_QUEUE_FAMILY_FOREIGN_EXT, qf);
        vkCmdWriteTimestamp(ccb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, q0 + 1);
        old = pic[slot];
        pic[slot] = own(in);
        behind[slot] = &e;  // stays where it is in the map
        view[slot] = e.view;
        pyramid[slot] = false;
        *changed = 0;
        const bool looks = kernels[size_t(first[slot]->kernel)] == "look";
        VkPipeline& pp = cpipe[looks];
        if (!pp) pp = pipeline(load(std::string(looks ? "take_look" : "take") + (grouped ? ".spv" : "_plain.spv")), cpl);
        vkCmdBindPipeline(ccb, VK_PIPELINE_BIND_POINT_COMPUTE, pp);
        const auto shrink = [&](Ext& x, size_t s) {
            const VkDescriptorSet ds = setFor(x, s);
            vkCmdBindDescriptorSets(ccb, VK_PIPELINE_BIND_POINT_COMPUTE, cpl, 0, 1, &ds, 0, nullptr);
            int32_t pc[8];
            std::copy_n(first[s]->pc, 8, pc);
            if (looks) std::copy_n(first[s]->pc + 16, 2, pc + 4);  // its two distances
            vkCmdPushConstants(ccb, cpl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
            vkCmdDispatch(ccb, uint32_t(first[s]->gx), uint32_t(first[s]->gy), 1);
        };
        if (seed && behind[slot ^ 1]) {  // the frame before this one was made with the other plan
            shrink(*behind[slot ^ 1], slot ^ 1);
            VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
            vkCmdPipelineBarrier(ccb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &m, 0, nullptr, 0, nullptr);
            vkCmdFillBuffer(ccb, count4, 0, 4, 0);
            sync(ccb);
        }
        seed = false;
        shrink(e, slot);
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(ccb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
        vkCmdWriteTimestamp(ccb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, q0 + 2);
        VK(vkEndCommandBuffer(ccb));
        batch.cb.push_back(ccb);
        if (fd >= 0) {
            VkImportSemaphoreFdInfoKHR ii{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
            ii.semaphore = drawn;
            ii.flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT;
            ii.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
            ii.fd = fd;  // closed by the driver
            VK(importFd(dev, &ii));
            batch.wait.push_back(drawn);
            batch.at.push_back(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        }
        cfence = joined();
        lastTake = cfence;  // forget() waits for this before freeing imported buffers
        submit();  // not with the frames after it: the answer would wait for them
    }

    uint32_t answer() {
        wait(cfence);
        cfence.reset();
        old.reset();
        double ms[2];
        times(RING + 1, ms);
        check.push_back(ms[1]);
        return *changed;
    }

    // Zero history images in one submission on `cb`: the HUD confidence (hud_stroke's output, read back by the next
    // pair), the subtitle "lately" (hud_text's output, likewise) and, with `motionToo`, the vectors a pair takes over from
    // the one before (`kept`). Plans without HUD protection have neither of the first two. Returns the submission's fence,
    // or none when there was nothing to clear. Same queue as the motion search: lands before the next pair reads them.
    Fence clearHistories(VkCommandBuffer cb, bool motionToo) {
        std::vector<int> old = motionToo ? kept : std::vector<int>{};
        for (const auto& o : ops) {
            if (o.type) continue;
            const std::string& k = kernels.at(size_t(o.kernel));
            if (k == "hud_stroke" || k == "hud_text") old.push_back(o.out);
        }
        if (old.empty()) return Fence{};
        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        VK(vkBeginCommandBuffer(cb, &bi));
        sync(cb, true);  // the drawing reads the vectors of the finer plan
        const VkClearColorValue zero{};
        for (int k : old) vkCmdClearColorImage(cb, img[size_t(k)].im, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &RNG);
        sync(cb);
        VK(vkEndCommandBuffer(cb));
        batch.cb.push_back(cb);
        const Fence done = joined();
        submit();
        return done;
    }

    // After a wasted early frame all histories hold a duplicate pair's: zero vectors are harmless motion
    // candidates, a duplicate pair's are not, and its HUD confidence and subtitle lately would linger just as long.
    void clearHistory() {
        if (const Fence done = clearHistories(ccb, true)) wait(done);  // ccb is recorded again by the next take(); duplicates are rare, so waiting is cheap
    }

    // A pair's motion pass has been submitted. Queue a copy of the scene-cut flag (the cut image's first texel)
    // behind it, to be read before the next pair: hud_stroke already zeroes its confidence on a cut pair, but
    // hud_text never looks at the flag, so its lately from the old scene would suppress a subtitle in the new one.
    // Without HUD protection there is no such history and nothing is queued, so that path pays nothing.
    void noteCut() {
        if (cutPending) resolveCut();  // should not happen (the next pair resolves first); never record over a live copy
        int cut = -1;
        bool hud = false;
        for (const auto& o : ops) {
            if (o.type) continue;
            const std::string& k = kernels.at(size_t(o.kernel));
            if (k == "cut") cut = o.out;
            hud = hud || k == "hud_stroke" || k == "hud_text";
        }
        if (cut < 0 || !hud) return;
        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        VK(vkBeginCommandBuffer(cutCb, &bi));
        sync(cutCb);  // the cut pass's write, visible to the copy
        const VkBufferImageCopy c{0, 0, 0, LAY, {0, 0, 0}, {1, 1, 1}};
        vkCmdCopyImageToBuffer(cutCb, img[size_t(cut)].im, VK_IMAGE_LAYOUT_GENERAL, cutBuf, 1, &c);
        const VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cutCb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
        VK(vkEndCommandBuffer(cutCb));
        batch.cb.push_back(cutCb);
        cutFence = joined();
        submit();
        cutPending = true;
    }

    // Before the next pair's motion pass is submitted: read the flag noteCut() copied and, on a scene cut, reset
    // the HUD and subtitle histories. The copy was queued a pair ago, so its fence has normally already signalled;
    // waiting is what makes the reset land before that pair rather than the one after. A plan swap meanwhile is
    // harmless: the copy already read the old plan's image, and the new plan's histories are cleared as fresh anyway.
    void resolveCut() {
        if (!cutPending) return;
        wait(cutFence);
        cutFence.reset();
        cutPending = false;
        if ((*cutFlag & 0x8000) || (*cutFlag & 0x7fff) <= 0x3800) return;  // the flag is 0.0 or 1.0 (0x3c00) as a half; 0x3800 is 0.5
        if (clearPending) {
            wait(clearFence);  // clearCb is recorded again below
            clearFence.reset();
            clearPending = false;
        }
        if (const Fence done = clearHistories(clearCb, false)) clearFence = done, clearPending = true;  // no wait: queued ahead of the pair
    }

    void swap() {
        const uint64_t before = cells();
        std::swap(static_cast<Work&>(*this), spare);
        for (uint32_t& s : sift.size) s = uint32_t(s * uint64_t(cells()) / before);
        pyramid[0] = pyramid[1] = false;
        fresh = seed = true;  // the history in it is old
        heldCur = -1;
        ++eased;
        std::printf("%s\n", id ? "light" : "normal");
    }

    // The picture between two real ones: interpolated, or black with BFI (then no search runs for it).
    void showMid() {
        black = bfi;
        show(!bfi);
        black = false;
    }

    // The interpolated frame and the real one after it, `toReal` later.
    void pair(int64_t toReal) {
        // A prepared frame may still own an image when we missed the early path.
        if (acquireLimit < (held ? 3u : 2u)) {
            real = false;
            showMid();
            target += toReal;
            real = true;
            return show(false);
        }
        uint32_t idx[2];
        int n = 0;  // frames that got a window image (window(): none when it went out of date with an image held)
        for (; n < 2; ++n) {
            Frame& f = ring[head];
            idx[n] = window(f);
            if (idx[n] == NO_IMAGE) break;
            head = (head + 1) % RING;
            motion(f, nullptr, !n && !bfi);
            black = bfi && !n;
            draw(f, idx[n]);
            black = false;
            add(f, idx[n]);
        }
        if (n) submit();
        real = false;
        if (n) present(idx[0]);
        target += toReal;
        real = true;
        if (n > 1) return present(idx[1]);
        // The window went out of date between the two. The real frame must not be missing: if the game stops now, no capture
        // follows and the interpolated picture would stay. The present above has rebuilt the swapchain, unless a prepared
        // frame still holds an image: then this is left out too and flushHeld() shows the real one.
        show(false);
    }

    // One more picture between the same two frames, for the moment `when`. The search is done, only the drawing is left.
    void again() {
        Frame& f = ring[head];
        const uint32_t idx = window(f);
        if (idx == NO_IMAGE) return;
        head = (head + 1) % RING;
        motion(f, nullptr, false);
        f.timed = f.again = true;
        real = false;
        black = bfi;  // not reached with BFI (more is off then), but a black picture is the safe one here
        draw(f, idx);
        black = false;
        send(f, idx);
    }

    int64_t plan() override {
        int64_t due = snap(target);
        if (due < lastDue + int64_t(refresh) * 3 / 4) due = lastDue + int64_t(refresh);
        lastDue = due;
        const bool tight = !real && Pace::tightPair(pairSpan, due - stamp, int64_t(refresh), dense);
        shots[pid] = {due, stamp, immediate ? now() : 0, real, pace.lead, tight, !real && dense, immediate, when};
        return immediate ? 0 : due;
    }

    // Before a present on a device that neither holds a picture back until its time nor says when it was shown. Every picture
    // is shown then, one a refresh. That suits a doubled 60 fps game; at 30 the real picture has to wait here, or the
    // interpolated one would be gone after one refresh and the real one stay for three.
    int64_t midSent = 0;
    void blind() override {
        const int64_t r = int64_t(refresh);
        if (!real) midSent = now();
        else if (pairSpan >= 2 * r) {
            const int64_t wait = midSent + pairSpan - r / 2 - now();
            if (wait > 0 && wait < 8 * r) std::this_thread::sleep_for(std::chrono::nanoseconds(wait));
        }
        if (trace) std::printf("U %d %lld\n", int(real), static_cast<long long>(now()));
        ++count;
        ++fpsOut;
    }

    void shown(uint32_t id, int64_t at) override {
        const auto it = shots.find(id);
        if (it == shots.end()) return;
        const Shot s = it->second;
        // Keep reporting the loss. Only exclude a single displaced real frame
        // from lead feedback when the next dense mid is back on time.
        const bool catchUp = !s.immediate && s.dense && id == lastId + 2 && lastShown &&
            Pace::caughtUp(int64_t(refresh), at - lastShown, lastOff, at - s.due);
        for (auto o = shots.begin(); o != it; ++o) {  // a later frame took their place
            ++lost;
            if (!o->second.immediate && !(catchUp && o->second.real)) pace.frame(at, o->second.lead, true);
            if (!o->second.real && (o->second.immediate || pace.lead == pace.hi)) ease.frame(true);
        }
        shots.erase(shots.begin(), std::next(it));
        ++count;
        ++fpsOut;
        // Late is a frame shown a refresh or more after it asked to be. Some screens show everything a refresh later for
        // seconds at a time, the game's own frames as well (the Duo, while something changes in every refresh): no lead
        // ends that, and a frame left out does not either. What the lead decides is whether our frame was there in time,
        // and a frame that was not comes later than the one before it. So only that counts as a miss.
        const int64_t r = int64_t(refresh);
        const bool fifoGap = s.immediate && lastImmediate && lastShown && at - lastShown >= 3*r/2;
        const bool fifoMiss = fifoGap && id == lastId + 1 && Latency::missedSlot(lastShown, at, s.submitted, r);
        if (s.immediate) {
            ++fifoFrames;
            fifoGaps += fifoGap;
            fifoMisses += fifoMiss;
            if (s.real) latency.presented(at - s.stamp, r);
        }
        const int64_t off = s.immediate ? 0 : at - s.due;
        const bool miss = off > int64_t(refresh);
        const bool behind = !lastShown || id != lastId + 1 ? miss : off - lastOff > int64_t(refresh) / 2;
        lastOff = off;
        late += miss;
        worse += behind;
        if (id >= caught) slow = behind ? slow + 1 : 0;
        if (!s.real) {
            const bool counts = behind && (id < caught || slow <= 2);  // a row of them is one miss
            if (!s.immediate) pace.frame(at, s.lead, counts, s.tight, s.dense);
            if (s.immediate) ease.frame(fifoMiss);
            else if (pace.lead == pace.hi) ease.frame(counts);  // with less, more lead is the cure
        }
        if (trace && s.real) std::printf("R %lld %lld %lld\n", static_cast<long long>(s.stamp), static_cast<long long>(at), static_cast<long long>(s.due));
        if (trace && !s.real) std::printf("M %lld %lld %lld %.2f\n", static_cast<long long>(s.stamp), static_cast<long long>(at), static_cast<long long>(s.due), double(s.when));  // interpolated: capture, shown, planned, moment
        (s.real ? latReal : latMid).push_back(double(at - s.stamp) / 1e6);
        if (lastShown && id == lastId + 1) ++outGaps[int(double(at - lastShown) / double(refresh) + .5)];
        lastShown = at;
        lastId = id;
        lastImmediate = s.immediate;
    }

    static std::string text(const std::map<int, int>& m) {
        std::string s;
        for (const auto& [k, v] : m) s += " " + std::to_string(k) + ":" + std::to_string(v);
        return s;
    }

    void report() {
        if (fps) {
            const double s = double(now() - fpsStart) / 1e9;
            if (s >= 1) {
                const double hz = 1e9 / double(refresh) / rest.mean;  // at rest only a few pictures are seen
                if (fpsStart && rest.state == Rest::WORK) std::printf("FPS %.0f %.0f\n", fpsIn / s, fpsOut / s);
                else if (fpsStart) std::printf("FPS %.0f %.0f rest\n", hz, hz);
                std::fflush(stdout);
                fpsIn = fpsOut = 0;
                fpsStart = now();
            }
        }
        const double el = double(now() - windowStart) / 1e9;
        if (el < 5) return;
        std::printf("STAT rest=%d light=%d eased=%d lead=%d downs=%d ups=%d in_fps=%.1f in_gaps=[%s ] same=%d dropped=%d made=%d out_fps=%.1f out_gaps=[%s ] late=%.2f%% lost=%d skipped=%d wasted=%d gpu_ms=%.2f gpu_p95=%.2f take_ms=%.2f out_real_ms=%.2f out_mid_ms=%.2f got_ms=%.2f got_p95=%.2f ready_ms=%.2f ready_p95=%.2f sent_ms=%.2f sent_p95=%.2f "
                    "stamp_to_mid_ms=%.1f stamp_to_real_ms=%.1f real_p95=%.1f last_stamp_ns=%lld worse=%d low_latency=%d fifo_frames=%d fifo_gaps=%d fifo_misses=%d coarse=%d bfi=%d\n",
                    int(rest.state != Rest::WORK), id, eased, pace.lead, pace.downs, pace.ups, frames / el, text(inGaps).c_str(), same, dropped, made, count / el, text(outGaps).c_str(), count ? 100.0 * late / count : 0.0, lost, skipped, wasted, pct(gpu, .5), pct(gpu, .95), pct(check, .5), pct(out[0], .5), pct(out[1], .5),
                    pct(got, .5), pct(got, .95), pct(arrive, .5), pct(arrive, .95), pct(sent, .5), pct(sent, .95), pct(latMid, .5), pct(latReal, .5), pct(latReal, .95), static_cast<long long>(stamp), worse,
                    int(immediate), fifoFrames, fifoGaps, fifoMisses, int(!fbCoarse.empty() && fits(*synth)), int(bfi));
        std::fflush(stdout);
        clear();
    }

    void clear() {
        inGaps.clear(), outGaps.clear(), got.clear(), arrive.clear(), sent.clear(), latReal.clear(), latMid.clear(), gpu.clear(), check.clear(), out[0].clear(), out[1].clear();
        worse = same = frames = made = late = lost = skipped = wasted = count = dropped = 0;
        fifoFrames = fifoGaps = fifoMisses = 0;
        windowStart = now();
    }

    // The overlay starts again with what it learned forgotten: the times of the refreshes are old by now. The lead that held
    // is kept (a pause in a menu should not cost 8 ms for the next seconds), only the misses are counted afresh.
    void restart() {
        phase = 0;
        pace.resume(now());
        latency = {};
        even.restart();
        blink.restart();
        ease.restart();
        shots.clear();
        sift = {};
        tilt = 0;
        lastShown = lastDue = 0;
        slow = 0, caught = pid;
    }

    void presentationMode(bool useImmediate) {
        if (immediate == useImmediate) return;
        // Android retains the last explicit buffer timestamp. Untimed FIFO
        // uses a dedicated producer which only receives zero timestamps.
        closeWindow();
        immediate = useImmediate;
        images = immediate ? 3 : 6;
        auto* window = latencySurface(immediate);
        if (immediate) {
            if (immediateWindow) ANativeWindow_release(immediateWindow);
            immediateWindow = window;
        }
        openWindow(immediate ? immediateWindow : outputWindow);
        shots.clear();
        lastShown = lastDue = lastOff = 0;
        slow = 0;
        caught = pid;
    }

    void change() {
        layers(false, rest.state != Rest::AWAY);
        if (trace) std::printf("REST %d %lld\n", int(rest.state), static_cast<long long>(now()));
        hidden = rest.state == Rest::WORK ? 6 : 0;
        if (hidden) restart();
    }

    // The next interpolated frame, recorded while there is nothing else to do. Only its input is missing.
    bool held = false;
    int heldCur = 0;
    uint32_t heldIdx = 0;
    void prepare() {
        Frame& f = ring[RING];
        if (held && heldCur == cur) return;
        if (!held) {
            if (f.busy && vkGetFenceStatus(dev, f.fence.get()) != VK_SUCCESS) return;
            heldIdx = window(f);
            if (heldIdx == NO_IMAGE) return;
            held = true;
        }
        heldCur = cur;
        cur ^= 1;
        motion(f, nullptr, true);
        cur ^= 1;
    }

    // The window went out of date while the prepared frame holds its image: the swapchain can only be rebuilt once that
    // image is back, and frames are left out until then (Engine::window()). So the image goes out now with the newest
    // real frame, not the prepared interpolation, whose input may never come; its motion pass is recorded again empty,
    // so nothing of it reaches the histories. That present rebuilds the swapchain.
    void flushHeld() {
        Frame& f = ring[RING];
        held = false;
        heldCur = -1;
        motion(f, nullptr, false);
        real = true;
        draw(f, heldIdx);
        send(f, heldIdx);
    }

    void run(double seconds) {
        const int64_t end = now() + int64_t(seconds * 1e9);
        int64_t r = int64_t(refresh);
        // less waiting for a CPU core; harmless if refused
        setpriority(PRIO_PROCESS, 0, -10);
        prctl(PR_SET_TIMERSLACK, 1000);
        bool have = false;
        clear();
        while (now() < end) {
            // a hot device may be taken from 120 to 60 Hz and back: plan for the new refresh from here on
            if (const int64_t c = cycleNow.exchange(0); c && std::abs(c - r) > r / 50) {
                pace.rate(now(), r, c);
                rest.rateChanged();
                refresh = uint64_t(r = c);
                restart();  // until the next frame was seen on the screen
                std::printf("refresh now %.3f ms\n", double(r) / 1e6);
                clear();
            }
            if (held && stale.stale) flushHeld();
            const bool busy = collect();
            if (rest.time(now())) change();
            AImage* in = nullptr;
            const int n = pending.exchange(0);
            int fd = -1;
            if (!n || !(importFd ? latest(&in, &fd) : AImageReader_acquireLatestImage(reader, &in) == AMEDIA_OK)) {
                // A prepared frame owns an acquired image across captures.
                // The low-latency path can reconnect the producer at a capture.
                const bool ahead = !bfi && !lowLatency && acquireLimit >= 2 && have && !bypass &&
                    pace.lead <= EARLY && rest.state == Rest::WORK;  // a black picture needs no search recorded ahead
                if (ahead) prepare();
                report();
                if (pending) continue;
                if (have && hudNew && rest.state == Rest::WORK && now() - sentAt > STILL) {
                    // the screen stands still, but not the frame rate window: the same picture again
                    target = now() + 2 * r;
                    pairSpan = 0, dense = false, real = true;
                    marks = quiet ? 0 : 1;
                    show(false);
                    shots.erase(pid - 1);  // says nothing about the pace
                }
                // until the next capture, but the system needs its buffers back, and we the next frame recorded
                pollfd p{bell, POLLIN, 0};
                poll(&p, 1, busy || (ahead && !(held && heldCur == cur)) ? 2 : 10);
                eventfd_t rung;
                eventfd_read(bell, &rung);
                continue;
            }
            if (rest.state == Rest::AWAY) {  // left over from before
                AImage_deleteAsync(in, fd);
                continue;
            }
            dropped += n - 1;
            int64_t s = 0;
            AImage_getTimestamp(in, &s);
            const int64_t at = seenAt = now();
            const int gap = int(double(s - stamp) / double(r) + .5);
            // below 15 fps the screen is mostly still: do not hold the new frame back
            even.more = more && !bfi && !lowLatency && displayTiming && anyTime();  // a black picture in every refresh would leave the real one a refresh in four
            even.most = std::min(MOST, moreMs * 1e6 / double(r));  // the same games on every screen: 30 fps is 4 refreshes at 120 Hz, 4.8 at 144
            Even next = even;  // kept if this turns out to be a new picture

            const bool useImmediate = lowLatency && !bypass && latency.active && gap <= 12;
            if (useImmediate != immediate) {
                presentationMode(useImmediate);
                if (trace) std::printf("LOW_LATENCY %d %lld\n", int(immediate), static_cast<long long>(s));
            }
            const bool isolated = !immediate && !bypass && pace.isolatedHold(gap, r, even.gaps);
            Even::Slot slot = next.step(gap, isolated);
            Blink nextBlink = blink;
            // Black stays for one refresh, also when the game stumbles and there is room for more.
            if (bfi) slot.mid = nextBlink.step(gap, r) && slot.mid >= 0 ? slot.real - 1 : -1;
            const bool interp = have && !bypass && (immediate ? gap >= 1 : slot.mid >= 0) && rest.state == Rest::WORK;
            if (flip) ease.light = s / 1000000000 & 1;
            if (ease.on && ease.light != bool(id) && rest.state == Rest::WORK) swap();  // not earlier: take() has to fill its images first
            take(in, fd);
            // With little lead the system wants the frame before the answer of the comparison is there. So it is sent
            // unseen. If the capture turns out to be no new picture, that frame looks like the one already shown.
            level(s, r);
            target = s + tilt + (immediate ? 1 : pace.lead + (interp ? slot.mid : bypass ? 0 : slot.real)) * r;
            // the interpolated pictures: one, or one in every refresh up to the real frame
            const int mids = interp && !immediate && next.fills() && anyTime() ? slot.real - slot.mid : 1;
            // Which moment they show: that of their refresh, also where a single one cannot be in the middle (24 and 40 fps).
            const bool any = interp && !immediate && displayTiming && even.on && anyTime();
            const auto moment = [&](int k) { return any ? float(slot.mid + k - slot.from) / float(slot.real - slot.from) : .5f; };
            when = moment(0);
            const int64_t toReal = interp ? (immediate ? r : (slot.real - slot.mid) * r) : 0;
            pairSpan = toReal;
            dense = Pace::densePair(toReal, r, next.gaps);
            if (dense && !immediate) {
                const int64_t due = snap(target);
                const bool regular = Pace::canProbe(gap, slot.mid, next.held, due - s, r) &&
                    due >= lastDue + r * 3 / 4;
                target += pace.reserve(at, due - s, r, regular) * r;
            }
            if (!immediate && interp && slot.real == 2 && (next.held || even.held) &&
                (isolated || (dense && gap == 2 && slot.mid == 1))) {
                const int64_t due = snap(target);
                if (pace.trimHeld(gap, r, due + toReal - s, due - lastDue, toReal)) {
                    target -= r;  // shift both pictures, keeping the held pair's 2+2 split
                    if (trace) std::printf("TRIM %lld %lld\n", static_cast<long long>(s), static_cast<long long>(due + toReal - s));
                }
            }
            const bool leave = interp && (immediate ? latency.skip(s, gap) :
                slow >= SLOW && (toReal <= r || mids > 1) && s - leftAt >= leavePause);
            // Not with BFI: after a duplicate no real picture follows, and the black one would stay (a paused game).
            const bool early = interp && !bfi && !leave && !sift.likely(s, r) &&
                (immediate || (pace.lead <= EARLY && !(gap < 4 && snap(target) < lastDue + r * 3 / 4)));
            bool motionSent = false;  // this capture's pair ran the motion pass, so its scene-cut flag is to be copied
            if (early) {
                resolveCut();  // before this pair is submitted, prepared frame or not: recording order is not execution order
                motionSent = true;
                const int64_t before = stamp;
                stamp = s;
                real = false;
                const bool ready = held && heldCur == cur;
                cur ^= 1;
                marks = quiet ? 0 : 2;
                if (ready) {
                    held = false;
                    draw(ring[RING], heldIdx);
                    send(ring[RING], heldIdx);
                } else {
                    show(true);
                }
                cur ^= 1;
                stamp = before;
                sent.push_back(double(sentAt - s) / 1e6);
            }
            const uint32_t diff = answer();
            if (trace) std::printf("C %lld %d %u\n", static_cast<long long>(s), gap, diff);
            if (sift.hold(s, r, diff, uint32_t(cells()))) {
                ++same;
                wasted += early;
                if (early) clearHistory();  // its motion pass overwrote the histories with a duplicate pair; no cut flag to copy from it
                report();
                continue;
            }
            got.push_back(double(at - s) / 1e6);
            arrive.push_back(double(now() - s) / 1e6);
            if (have) ++inGaps[gap];
            stamp = s;
            if (lowLatency && !bypass) latency.capture(s, r);
            even = next;
            blink = nextBlink;
            cur ^= 1;
            ++frames;
            ++fpsIn;
            if (rest.state == Rest::WORK) ease.picture(s, gap);
            if (!bypass && !noRest && rest.picture(gap, s)) change();
            if (rest.state != Rest::WORK) {
                if (motionSent) noteCut();  // the early pair already ran; its flag is read before the next pair, whenever that is
                have = true;
                report();
                continue;
            }
            if (!record.empty()) keepFrame(diff > cells() / 100 * 45 && gap <= 6);
            marks = quiet ? 0 : interp ? 2 : 1;
            const bool skipping = !early && (leave || (!immediate && interp && gap < 4 && snap(target) < lastDue + r * 3 / 4));
            if (early) {
                ++made;
                const int64_t last = target + toReal;
                for (int k = 1; k < mids; ++k) target += r, when = moment(k), again();
                target = last;
            } else if (skipping) {
                // Its refresh is taken (the game stumbled, or the lead just went down). At this rate no refresh is free
                // later on, so waiting for one would delay everything from now on. Leave this picture out instead.
                ++skipped;
                if (leave && immediate) latency.skipped(s);
                if (leave && !immediate) {
                    leavePause = s - leftAt < 4 * leavePause ? std::min(leavePause * 2, 64 * Pace::SEC) : Pace::SEC;
                    leftAt = s;
                    slow = 0, caught = pid;
                }
                target += toReal;
            } else if (interp) {
                resolveCut();  // before this pair, as on the early path
                ++made;
                if (mids > 1) {
                    const int64_t last = target + toReal;
                    real = false;
                    showMid();
                    for (int k = 1; k < mids; ++k) target += r, when = moment(k), again();
                    target = last;
                    real = true;
                    show(false);
                } else pair(toReal);
                motionSent = !bfi;  // a black picture runs no motion pass, so there is no scene-cut flag to copy
            }
            real = true;
            if (early || !interp || skipping) show(false);
            have = true;
            if (hidden && !--hidden) {
                layers(true, true);
                restart();
            }
            if (motionSent) noteCut();
            report();
        }
    }

    // Last input pair and result, for checking what the overlay showed (screenshots skip it).
    void dump(const std::string& path) {
        vkDeviceWaitIdle(dev);
        const VkDeviceSize px = VkDeviceSize(W) * VkDeviceSize(H) * 4;
        void* p;
        const VkBuffer b = hostBuffer(px * 3, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &p);
        cur ^= 1;
        picture(false, b, 0);
        cur ^= 1;
        picture(true, b, px);
        picture(false, b, 2 * px);
        FILE* o = std::fopen(path.c_str(), "wb");
        if (!o || std::fwrite(p, 1, size_t(px * 3), o) != size_t(px * 3)) std::printf("dump failed\n");
        if (o) std::fclose(o);
    }
};

Live live;
}  // namespace

// Returns the Surface the screen mirror has to draw into.
extern "C" JNIEXPORT jobject JNICALL Java_Live_open(JNIEnv* env, jclass, jstring dir, jobject out, jint low, jint high, jboolean bypass, jboolean trace) {
    const char* d = env->GetStringUTFChars(dir, nullptr);
    const std::string folder = std::string(d) + "/";
    live.load = [folder](const std::string& n) { return file(folder + n); };
    env->ReleaseStringUTFChars(dir, d);
    live.pace.set(low, high);
    live.bypass = bypass;
    live.trace = trace;
    if (const char* e = std::getenv("FG_RECORD")) live.record = e;
    live.direct = true;
    live.even.on = !std::getenv("FG_UNEVEN");
    live.coarse = std::getenv("FG_COARSE");
    live.images = 6;  // a frame can be sent five refreshes ahead
    live.turns = !std::getenv("FG_NOTURN");
    live.init();
    if (access((folder + "light.bin").c_str(), R_OK) == 0) {
        live.spare.id = 1;
        live.read(live.spare, "light.bin");
        live.ease.on = true;
        live.ease.load = [] {  // of the last second; not every device lets us read it
            unsigned long long busy = 0, all = 0;
            if (FILE* f = std::fopen("/sys/class/kgsl/kgsl-3d0/gpubusy", "r")) {
                if (std::fscanf(f, "%llu %llu", &busy, &all) != 2) all = 0;
                std::fclose(f);
            }
            return all ? double(busy) / double(all) : -1;
        };
    }
    live.initCompare();
    live.initHud();
    std::printf("GPU priority: %s\n", live.high ? "high" : "normal");
    // Qualcomm's allocator compresses a buffer for the GPU only if asked by this bit of its own (the GPU driver sets it for the
    // windows of apps). Every read and the system's own drawing of the capture get cheaper: 49 -> 38 % load on the Duo.
    const uint64_t use = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, packed = live.qualcomm && !std::getenv("FG_LINEAR") ? AHARDWAREBUFFER_USAGE_VENDOR_0 : 0;
    const auto reader = [](uint64_t u) { return AImageReader_newWithUsage(live.W, live.H, AIMAGE_FORMAT_RGBA_8888, u, RING + 2, &live.reader) == AMEDIA_OK; };
    if (!reader(use | packed) && !reader(use)) DIE("image reader");
    AImageReader_ImageListener l{&live, [](void* c, AImageReader*) { ++static_cast<Live*>(c)->pending, eventfd_write(static_cast<Live*>(c)->bell, 1); }};
    AImageReader_setImageListener(live.reader, &l);
    ANativeWindow* in = nullptr;
    AImageReader_getWindow(live.reader, &in);
    live.outputWindow = ANativeWindow_fromSurface(env, out);
    live.openWindow(live.outputWindow);
    return ANativeWindow_toSurface(env, in);
}

// px: a direct buffer with w * h pixels, or null to only move the window; w = 0: no window. False: too large to be part of the picture.
extern "C" JNIEXPORT jboolean JNICALL Java_Live_drawHud(JNIEnv* env, jclass, jobject px, jint x, jint y, jint w, jint h) {
    if (w < 0 || h < 0 || int64_t(w) * h > Live::HUD_MAX) return JNI_FALSE;
    live.setHud(px ? env->GetDirectBufferAddress(px) : nullptr, x, y, w, h);
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_Live_refresh(JNIEnv*, jclass, jdouble hz) {
    if (hz >= 20 && hz <= 500) live.cycleNow = int64_t(1e9 / hz);
}

extern "C" JNIEXPORT void JNICALL Java_Live_run(JNIEnv* env, jclass c, jdouble seconds, jstring dump) {
    const jmethodID m = env->GetStaticMethodID(c, "layers", "(ZZ)V");
    live.layers = [=](bool overlay, bool mirror) { env->CallStaticVoidMethod(c, m, jboolean(overlay), jboolean(mirror)); };
    if (live.lowLatency) {
        const jmethodID l = env->GetStaticMethodID(c, "latencySurface", "(Z)Landroid/view/Surface;");
        if (!l) return;
        live.latencySurface = [=](bool enabled) -> ANativeWindow* {
            jobject surface = env->CallStaticObjectMethod(c, l, jboolean(enabled));
            if (env->ExceptionCheck()) DIE("low latency surface");
            if (!enabled) return nullptr;
            if (!surface) DIE("missing low latency surface");
            auto* window = ANativeWindow_fromSurface(env, surface);
            env->DeleteLocalRef(surface);
            if (!window) DIE("missing low latency window");
            return window;
        };
    }
    live.run(seconds);
    if (dump) {
        const char* d = env->GetStringUTFChars(dump, nullptr);
        live.dump(d);
        env->ReleaseStringUTFChars(dump, d);
    }
    live.closeWindow();
    if (live.immediateWindow) ANativeWindow_release(live.immediateWindow);
    ANativeWindow_release(live.outputWindow);
    live.outputWindow = nullptr;
}
