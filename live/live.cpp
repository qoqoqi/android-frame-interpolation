// Live interpolation of whatever is on the screen. Loaded by Live.java inside an adb shell process.
// screen mirror (AHardwareBuffer) -> Engine -> overlay layer that the mirror does not see
// or, with the compositor tap (../root): the game's own buffers -> Engine -> overlay over the game
#define FG_TAG "fglive"
#include "../engine/engine.hpp"
#include "latency.hpp"
#include "drain.hpp"
#include "even.hpp"
#include "sixty.hpp"
#include "pace.hpp"
#include "rest.hpp"
#include "sift.hpp"
#include "../root/compose/wire.hpp"

#include <android/choreographer.h>
#include <android/looper.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <dlfcn.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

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
    static constexpr int EARLY = 2;  // up to this lead, frames are sent before the capture is checked
    bool lowLatency = std::getenv("FG_LOW_LATENCY") != nullptr;
    Latency latency;
    bool immediate = false;
    int fifoFrames = 0, fifoGaps = 0, fifoMisses = 0;
    bool lastImmediate = false;
    ANativeWindow* outputWindow = nullptr;
    ANativeWindow* immediateWindow = nullptr;
    std::function<ANativeWindow*(bool)> latencySurface;
    Pace pace;            // its lead: refreshes between the capture timestamp and the first frame made from it
    const bool noRest = std::getenv("FG_NOREST");
    const bool fps = std::getenv("FG_FPS");  // one line per second: frames in and out
    int fpsIn = 0, fpsOut = 0;
    int64_t fpsStart = 0;
    std::atomic<int64_t> cycleNow{0};  // the refresh of the screen has changed to this (ns)
    const bool more = std::getenv("FG_MORE");  // a picture for every refresh from a game at 30 to 45 fps
    const double moreMs = more && std::atof(std::getenv("FG_MORE")) > 1 ? std::atof(std::getenv("FG_MORE")) : 37.5;  // FG_MORE=<ms>: games down to this beat, for tests
    const double goal = std::getenv("FG_GOAL") ? std::atof(std::getenv("FG_GOAL")) : 0;  // slower games on a fixed grid of so many fps
    Sixty grid;
    int64_t gridAt = 0;  // the refresh the last capture belongs to
    static constexpr double MOST = 6.5;  // no more pictures than the ring of frames has room for
    Even even;  // which of the refreshes after the lead
    Rest rest;
    // With something new in every refresh no refresh is free: once the system has skipped one, all frames after it are late,
    // too. Leaving out an interpolated frame can end that, but not always (Mario Kart in Skull: never). Then it is tried less
    // and less often: late by the same 8 ms all the time is no judder, missing frames are.
    static constexpr int SLOW = 4;  // so many late in a row
    int slow = 0;
    int64_t leftAt = 0, leavePause = Pace::SEC;
    Drain drain;
    const bool noDrain = std::getenv("FG_NODRAIN");
    bool owed = false;  // the newest real picture was left out: shown if no other follows
    uint32_t caught = 0;  // frames before this id were planned before that
    int hidden = 0;  // pictures to send before the overlay is shown again
    bool swapping = false;  // hidden only because the window changes: nothing learned is out of date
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
    VkFramebuffer offFb = VK_NULL_HANDLE;
    void picture(bool interp, VkBuffer to, VkDeviceSize at) {
        if (!offFb) {
            offImg.w = W, offImg.h = H;
            image(offImg, true);
            offFb = framebuffer(offImg.im, uint32_t(W), uint32_t(H));
        }
        Frame& f = ring[head];
        reap(f);
        motion(f, nullptr, false);
        f.timed = interp;
        draw(f, 0, offFb);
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
    VkPipeline cpipe = VK_NULL_HANDLE;
    bool grouped;           // the GPU can add up over a group of threads
    VkCommandBuffer ccb;  // compare: reused only after its fence
    Fence cfence;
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
        // Two sets per imported buffer (EXT_MAX buffers): sized past that sum.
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
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool = pool;
        ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ca.commandBufferCount = 1;
        VK(vkAllocateCommandBuffers(dev, &ca, &ccb));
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
    VkPipeline hudPipe = VK_NULL_HANDLE;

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
        hudPipe = drawing("hud.spv", hudPl);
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

    void above(VkCommandBuffer cb) override {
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
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, hudPipe);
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
        VkDescriptorSet& ds = e.ds[slot];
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

    // Puts the capture in the place of the older frame, makes the matching picture of it at analysis size (look) and counts where that differs
    // from the newest frame. The capture itself is not copied: it stays ours until no frame shows it any more.
    // `fd`: signals when the capture is drawn, -1 if it is.
    Pic old;  // the one it replaces
    Ext* behind[2]{};
    void take(Pic in, int fd) {
        const size_t slot = size_t(cur ^ 1);
        Ext& e = import(in.get());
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
        pic[slot] = std::move(in);
        behind[slot] = &e;  // stays where it is in the map
        view[slot] = e.view;
        pyramid[slot] = false;
        *changed = 0;
        if (!cpipe) cpipe = pipeline(load(grouped ? "take.spv" : "take_plain.spv"), cpl);
        vkCmdBindPipeline(ccb, VK_PIPELINE_BIND_POINT_COMPUTE, cpipe);
        const VkDescriptorSet ds = setFor(e, slot);
        vkCmdBindDescriptorSets(ccb, VK_PIPELINE_BIND_POINT_COMPUTE, cpl, 0, 1, &ds, 0, nullptr);
        int32_t pc[8]{};
        std::copy_n(first[slot]->pc, 4, pc);
        std::copy_n(first[slot]->pc + 16, 2, pc + 4);  // its two distances
        vkCmdPushConstants(ccb, cpl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
        vkCmdDispatch(ccb, uint32_t(first[slot]->gx), uint32_t(first[slot]->gy), 1);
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

    // After a wasted early frame the vectors a pair takes over from the one before (`kept`) are those of a duplicate pair:
    // zero vectors are harmless motion candidates, a duplicate pair's are not. Same queue as the motion search, so this lands
    // before the next pair reads them. ccb is recorded again by the next take(); duplicates are rare, so waiting is cheap.
    void clearHistory() {
        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        VK(vkBeginCommandBuffer(ccb, &bi));
        sync(ccb, true);  // the drawing reads the vectors
        const VkClearColorValue zero{};
        for (int k : kept) vkCmdClearColorImage(ccb, img[size_t(k)].im, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &RNG);
        sync(ccb);
        VK(vkEndCommandBuffer(ccb));
        batch.cb.push_back(ccb);
        const Fence done = joined();
        submit();
        wait(done);
    }

    // The interpolated frame and the real one after it, `toReal` later.
    void pair(int64_t toReal) {
        // A prepared frame may still own an image when we missed the early path.
        if (acquireLimit < (held ? 3u : 2u)) {
            real = false;
            show(true);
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
            motion(f, nullptr, !n);
            draw(f, idx[n]);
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
        draw(f, idx);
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
        if (!s.immediate) drain.shown(id, miss);
        worse += behind;
        if (id >= caught) slow = behind ? slow + 1 : 0;
        if (!s.real) {
            const bool counts = behind && (id < caught || slow <= 2);  // a row of them is one miss
            if (!s.immediate) pace.frame(at, s.lead, counts, s.tight, s.dense);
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
        std::printf("STAT rest=%d lead=%d downs=%d ups=%d in_fps=%.1f in_gaps=[%s ] same=%d dropped=%d made=%d out_fps=%.1f out_gaps=[%s ] late=%.2f%% lost=%d skipped=%d wasted=%d gpu_ms=%.2f gpu_p95=%.2f take_ms=%.2f out_real_ms=%.2f out_mid_ms=%.2f got_ms=%.2f got_p95=%.2f ready_ms=%.2f ready_p95=%.2f sent_ms=%.2f sent_p95=%.2f "
                    "stamp_to_mid_ms=%.1f stamp_to_real_ms=%.1f real_p95=%.1f last_stamp_ns=%lld worse=%d drained=%d/%d low_latency=%d fifo_frames=%d fifo_gaps=%d fifo_misses=%d\n",
                    int(rest.state != Rest::WORK), pace.lead, pace.downs, pace.ups, frames / el, text(inGaps).c_str(), same, dropped, made, count / el, text(outGaps).c_str(), count ? 100.0 * late / count : 0.0, lost, skipped, wasted, pct(gpu, .5), pct(gpu, .95), pct(check, .5), pct(out[0], .5), pct(out[1], .5),
                    pct(got, .5), pct(got, .95), pct(arrive, .5), pct(arrive, .95), pct(sent, .5), pct(sent, .95), pct(latMid, .5), pct(latReal, .5), pct(latReal, .95), static_cast<long long>(stamp), worse, drain.freed, drain.left,
                    int(immediate), fifoFrames, fifoGaps, fifoMisses);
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
        latency.reset(stamp, true);
        even.restart();
        grid.restart();
        gridAt = 0;
        shots.clear();
        sift = {};
        tilt = 0;
        lastShown = lastDue = 0;
        slow = 0, caught = pid;
        drain.restart(pid);
        owed = false;
    }

    void presentationMode(bool useImmediate) {
        if (immediate == useImmediate) return;
        // Android retains the last explicit buffer timestamp. Untimed FIFO
        // uses a dedicated producer which only receives zero timestamps.
        // The window that comes to the front still holds the picture it showed last, seconds ago: the game itself is seen
        // until a few new ones have arrived.
        if (!hidden && rest.state == Rest::WORK) {
            layers(false, true);
            hidden = 6;
            swapping = true;
        }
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
        drain.restart(pid);
    }

    void change() {
        layers(false, rest.state != Rest::AWAY);
        if (trace) std::printf("REST %d %lld\n", int(rest.state), static_cast<long long>(now()));
        hidden = rest.state == Rest::WORK ? 6 : 0;
        swapping = false;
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

    // --- FG_TAP: the game's own buffers from the compositor tap (../root, AYN and Retroid devices only) instead of the mirror ---
    // The tap runs inside SurfaceFlinger and hands over each buffer of the game the moment SurfaceFlinger receives it: on
    // the Duo with Skull 23 ms before the mirror has it.
    bool tapped = false;
    int tapListen = -1, tapSock = -1;
    uint32_t tapUid = 0;
    bool tapChecked = false;  // no secure window in the app (Live.java looked); without it the tap sends nothing
    static constexpr int TAP_OTHER_SIZE = 5;  // exit code: the buffers are not of the planned size ("tell buffers WxH" says which)
    // An app can have several layers of the same size (Skull on the Duo: one per screen). The one on the main screen is
    // found by the id of the buffer SurfaceFlinger showed there (Live.java); until then the tap sends all of them.
    // While an app opens, its buffers are replaced as soon as the system bars are gone, and those from before never come again.
    // So Live.java looks several times (tapShown), and any of the last few it saw will do.
    std::atomic<uint64_t> tapBuffers[8] = {};
    std::atomic<uint32_t> tapLayer{0};
    bool tapFits = false;     // a picture of the planned size came
    int64_t tapOther = 0;     // before that: since when they have another size
    int64_t tapSince = 0;
    int (*bufferId)(const AHardwareBuffer*, uint64_t*) = nullptr;  // AHardwareBuffer_getId, Android 12 and later
    tap::Receiver<AHardwareBuffer*> rx;
    static bool recvBuffer(int from, AHardwareBuffer** b) { return AHardwareBuffer_recvHandleFromUnixSocket(from, b) == 0; }
    static void letGo(AHardwareBuffer* b) { AHardwareBuffer_release(b); }

    // Only SurfaceFlinger may send pictures: anything else that reached the name would be shown above the game.
    static bool fromCompositor(int s) {
        ucred who{};
        socklen_t wl = sizeof who;
        if (getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &wl) || who.uid != 1000) return false;  // AID_SYSTEM
        char label[128] = {};  // given by the kernel, and only init starts something with this one
        wl = sizeof label - 1;
        return !getsockopt(s, SOL_SOCKET, SO_PEERSEC, label, &wl) && !std::strcmp(label, "u:r:surfaceflinger:s0");
    }

    // The tap connects to us (it tries once a second) and is told which app to follow.
    bool tapListenOn(uint32_t uid, bool checked, uint64_t buffer) {
        tapUid = uid, tapChecked = checked;
        tapShown(buffer);
        if (void* nw = dlopen("libnativewindow.so", RTLD_NOW | RTLD_NOLOAD))
            bufferId = reinterpret_cast<int (*)(const AHardwareBuffer*, uint64_t*)>(dlsym(nw, "AHardwareBuffer_getId"));
        if (!bufferId) {
            std::printf("tap: no AHardwareBuffer_getId\n");
            return false;
        }
        tapListen = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::memcpy(a.sun_path + 1, tap::SOCKET, sizeof tap::SOCKET - 1);
        const socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + 1 + sizeof tap::SOCKET - 1);
        if (tapListen < 0 || bind(tapListen, reinterpret_cast<sockaddr*>(&a), len) || listen(tapListen, 2)) {
            std::printf("tap: cannot listen (%s)\n", std::strerror(errno));
            return false;
        }
        for (int k = 0; k < 30 && tapSock < 0; ++k) {
            pollfd p{tapListen, POLLIN, 0};
            poll(&p, 1, 100);
            tapAccept();
        }
        if (tapSock < 0) std::printf("tap: SurfaceFlinger did not connect (is the tap loaded?)\n");
        tapped = tapSock >= 0;
        return tapped;
    }

    void tapAccept() {
        if (tapSock >= 0) return;
        const int s = accept4(tapListen, nullptr, nullptr, SOCK_CLOEXEC);  // blocking, but see SO_RCVTIMEO
        if (s < 0) return;
        if (!fromCompositor(s)) {
            close(s);
            return;
        }
        const timeval tv{0, 100000};  // a message cut in two by a stalled sender does not hold us longer
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        if (!want(s, tapLayer ? tapLayer.load() : tap::ALL_LAYERS)) {
            close(s);
            return;
        }
        tapSock = s;
        tapSince = now();
        std::printf("tap: connected, following uid %u\n", tapUid);
        std::fflush(stdout);
    }

    // From a thread of Live.java: the main screen shows this buffer now. True once its layer is known.
    bool tapShown(uint64_t buffer) {
        bool known = !buffer;
        for (auto& b : tapBuffers) known |= b == buffer;
        if (!known) tapBuffers[tapNext++ % std::size(tapBuffers)] = buffer;
        return tapLayer != 0;
    }
    uint32_t tapNext = 0;  // tapShown only

    bool wasShown(uint64_t buffer) const {
        for (const auto& b : tapBuffers)
            if (buffer && b == buffer) return true;
        return false;
    }

    bool want(int s, uint32_t layer) {
        tap::Msg w;
        w.kind = tap::WANT, w.uid = tapUid, w.frame = (tapChecked ? uint64_t(1) << 63 : 0) | layer;
        return tap::put(s, w) == tap::OK;
    }

    void tapClose() {
        close(tapSock);
        tapSock = -1;
        rx.reset(letGo);  // the imported ones stay known (the GPU memory holds its own reference)
        std::printf("tap: line closed\n");
        std::fflush(stdout);
    }

    // The newest frame of the planned size that came, with a reference of ours and its fence; those before it are let go.
    int tapLatest(AHardwareBuffer** hb, int* fd, tap::Msg* m) {
        tapAccept();
        int n = 0;
        while (tapSock >= 0) {
            pollfd p{tapSock, POLLIN, 0};
            if (poll(&p, 1, 0) <= 0) break;
            tap::Msg x;
            int f = -1;
            if (!(p.revents & POLLIN) || !rx.next(tapSock, &x, &f, recvBuffer, letGo)) {
                tapClose();
                break;
            }
            if (!tapLayer) {  // FRAME: usage is the layer
                uint64_t id = 0;
                if (bufferId(rx.slot[x.slot], &id) == 0 && wasShown(id) && want(tapSock, uint32_t(x.usage))) {
                    tapLayer = uint32_t(x.usage);
                    std::printf("tap: the main screen shows layer %u\n", tapLayer.load());
                    std::fflush(stdout);
                } else {
                    if (f >= 0) close(f);
                    if (now() - tapSince > 3 * Pace::SEC) DIE("tap: no frame with a buffer the main screen showed came in 3 s");
                    continue;
                }
            }
            if (x.usage != tapLayer) {  // sent before the tap had our answer
                if (f >= 0) close(f);
                continue;
            }
            if (int(x.width) != W || int(x.height) != H) {  // the plan is made for one size: whoever started us makes another
                if (f >= 0) close(f);
                if (!tapFits) {  // an app that is just opening may still grow to the planned size
                    if (!tapOther) tapOther = now();
                    if (now() - tapOther < Pace::SEC) continue;
                }
                std::printf("tell buffers %ux%u\n", x.width, x.height);
                std::fflush(stdout);
                _exit(TAP_OTHER_SIZE);
            }
            tapFits = true;
            if (*hb) AHardwareBuffer_release(*hb);
            if (*fd >= 0) close(*fd);
            *hb = rx.slot[x.slot];
            AHardwareBuffer_acquire(*hb);
            *fd = f, *m = x;
            ++n;
        }
        return n;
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
            AHardwareBuffer* hb = nullptr;
            tap::Msg tm;
            int fd = -1;
            const int n = tapped ? tapLatest(&hb, &fd, &tm) : pending.exchange(0);
            if (!n || !(tapped || (importFd ? latest(&in, &fd) : AImageReader_acquireLatestImage(reader, &in) == AMEDIA_OK))) {
                // A prepared frame owns an acquired image across captures.
                // The low-latency path can reconnect the producer at a capture.
                const bool ahead = !lowLatency && acquireLimit >= 2 && have && !bypass &&
                    pace.lead <= EARLY && rest.state == Rest::WORK;
                if (ahead) prepare();
                report();
                if (pending) continue;
                if (owed && now() - sentAt > 4 * r) {  // the game stopped right after the real picture was left out
                    owed = false;
                    target = now() + 2 * r;
                    pairSpan = 0, dense = false, real = true;
                    show(false);
                    shots.erase(pid - 1);
                }
                if (have && hudNew && rest.state == Rest::WORK && now() - sentAt > STILL) {
                    // the screen stands still, but not the frame rate window: the same picture again
                    target = now() + 2 * r;
                    pairSpan = 0, dense = false, real = true;
                    show(false);
                    shots.erase(pid - 1);  // says nothing about the pace
                }
                // until the next capture, but the system needs its buffers back, and we the next frame recorded
                pollfd p{tapped ? (tapSock >= 0 ? tapSock : tapListen) : bell, POLLIN, 0};
                poll(&p, 1, busy || (ahead && !(held && heldCur == cur)) ? 2 : 10);
                eventfd_t rung;
                if (!tapped) eventfd_read(bell, &rung);
                continue;
            }
            if (rest.state == Rest::AWAY) {  // left over from before
                if (in) AImage_deleteAsync(in, fd);
                else {
                    letGo(hb);
                    if (fd >= 0) close(fd);
                }
                continue;
            }
            dropped += n - 1;
            int64_t s = 0;
            if (in) AImage_getTimestamp(in, &s);
            else s = tm.queued;  // when SurfaceFlinger got it from the game
            if (tapped && !importFd && fd >= 0) {  // the GPU cannot wait for the game's drawing itself
                pollfd p{fd, POLLIN, 0};
                poll(&p, 1, 100);
                close(fd), fd = -1;
            }
            const int64_t at = seenAt = now();
            const int gap = int(double(s - stamp) / double(r) + .5);
            // below 15 fps the screen is mostly still: do not hold the new frame back
            even.more = more && !lowLatency && displayTiming;
            even.most = std::min(MOST, moreMs * 1e6 / double(r));  // the same games on every screen: 30 fps is 4 refreshes at 120 Hz, 4.8 at 144
            Even next = even;  // kept if this turns out to be a new picture
            // The grid counts whole refreshes from one capture to the next. The rounded distance of their times will not do:
            // where the times waver within a refresh (AYN Nova), it is now and then one off from the refreshes the two are
            // planned from, and the pictures come 1 and 3 refreshes apart instead of 2.
            level(s, r);
            int64_t slotAt = snap(s + tilt);
            if (gridAt && slotAt < gridAt + r / 2 && gap > 0) slotAt = gridAt + r;
            const int steps = gridAt ? int(std::min(1000., double(slotAt - gridAt) / double(r) + .5)) : gap;
            Sixty nextGrid = grid;
            nextGrid.span = Sixty::grid(1e9 / double(r), goal);
            nextGrid.spare = goal > 60 ? 2 : 0;  // one picture held for 16 ms is hardly seen; at 60 fps it would be 33
            nextGrid.least = goal > 60 ? 1e9 / 70 / double(r) : 0;  // from about 70 fps on a game is smooth: it keeps its real pictures
            Sixty::Shot fixed[Sixty::MOST];
            // -1: the ordinary way (the start, a still screen, a game faster than the grid)
            int onGrid = goal > 0 && !lowLatency && displayTiming && !bypass ? nextGrid.step(steps, fixed) : -1;
            if (!have || rest.state != Rest::WORK) onGrid = -1;

            const bool useImmediate = lowLatency && !bypass && latency.active && gap <= 12;
            if (useImmediate != immediate) {
                presentationMode(useImmediate);
                if (trace) std::printf("LOW_LATENCY %d %lld\n", int(immediate), static_cast<long long>(s));
            }
            const bool isolated = !immediate && !bypass && pace.isolatedHold(gap, r, even.gaps);
            const Even::Slot slot = next.step(gap, isolated);
            const bool interp = onGrid < 0 && have && !bypass && (immediate ? gap >= 1 : slot.mid >= 0) && rest.state == Rest::WORK;
            take(in ? own(in) : Pic(hb, letGo), fd);
            // With little lead the system wants the frame before the answer of the comparison is there. So it is sent
            // unseen. If the capture turns out to be no new picture, that frame looks like the one already shown.
            target = s + tilt + (immediate ? 1 : pace.lead + (interp ? slot.mid : bypass ? 0 : slot.real)) * r;
            // the interpolated pictures: one, or one in every refresh up to the real frame
            const int mids = interp && !immediate && next.fills() ? slot.real - slot.mid : 1;
            // Which moment they show: that of their refresh, also where a single one cannot be in the middle (24 and 40 fps).
            const bool any = interp && !immediate && displayTiming && even.on;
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
            const bool draining = !noDrain && interp && !immediate && (toReal <= r || mids > 1) && drain.due(s);
            const bool leaveReal = draining && drain.real;
            const bool leave = interp && ((draining && !drain.real) || (immediate ? latency.skip(s, gap) :
                slow >= SLOW && (toReal <= r || mids > 1) && s - leftAt >= leavePause));
            const bool early = interp && !leave && !sift.likely(s, r) &&
                (immediate || (pace.lead <= EARLY && !(gap < 4 && snap(target) < lastDue + r * 3 / 4)));
            if (early) {
                const int64_t before = stamp;
                stamp = s;
                real = false;
                const bool ready = held && heldCur == cur;
                cur ^= 1;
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
                if (early) clearHistory();  // its motion pass overwrote the vectors with those of a duplicate pair
                report();
                continue;
            }
            got.push_back(double(at - s) / 1e6);
            arrive.push_back(double(now() - s) / 1e6);
            if (have) ++inGaps[gap];
            stamp = s;
            if (lowLatency && !bypass) latency.capture(s, r);
            even = next;
            grid = nextGrid, gridAt = slotAt;
            cur ^= 1;
            ++frames;
            ++fpsIn;
            if (!bypass && !noRest && rest.picture(gap, s)) change();
            if (rest.state != Rest::WORK) {
                have = true;
                report();
                continue;
            }
            if (!record.empty()) keepFrame(diff > cells() / 100 * 45 && gap <= 6);
            const bool skipping = !early && (leave || (!immediate && interp && gap < 4 && snap(target) < lastDue + r * 3 / 4));
            if (onGrid >= 0) {
                // The pictures of the grid points between the two captures; there may be none.
                const int64_t base = slotAt + pace.lead * r;
                bool first = true;
                pairSpan = nextGrid.span * r;
                // With a picture in every refresh none is free to catch up in (see SLOW): leave a made one out.
                bool without = nextGrid.span == 1 && slow >= SLOW && s - leftAt >= leavePause;
                bool draining = !noDrain && nextGrid.span == 1 && drain.due(s);
                for (int k = 0; k < onGrid; ++k) {
                    target = base + fixed[k].at * r;
                    when = fixed[k].when;
                    if (draining && (when >= 1) == drain.real) {
                        draining = without = false;
                        ++skipped;
                        drain.leave(s, pid);
                        continue;
                    }
                    if (without && when < 1) {
                        without = false;
                        ++skipped;
                        leavePause = s - leftAt < 4 * leavePause ? std::min(leavePause * 2, 64 * Pace::SEC) : Pace::SEC;
                        leftAt = s;
                        slow = 0, caught = pid;
                        continue;
                    }
                    if ((real = when >= 1)) show(false);
                    else if (!first) again();
                    else {
                        ++made;
                        first = false;
                        if (held && heldCur == (cur ^ 1)) {  // prepare()d for just this pair
                            held = false;
                            draw(ring[RING], heldIdx);
                            send(ring[RING], heldIdx);
                        } else {
                            show(true);
                        }
                    }
                }
            } else if (early) {
                ++made;
                const int64_t last = target + toReal;
                for (int k = 1; k < mids; ++k) target += r, when = moment(k), again();
                target = last;
            } else if (skipping) {
                // Its refresh is taken (the game stumbled, or the lead just went down). At this rate no refresh is free
                // later on, so waiting for one would delay everything from now on. Leave this picture out instead.
                ++skipped;
                if (leave && immediate) latency.skipped(s);
                if (leave && draining) drain.leave(s, pid);
                else if (leave && !immediate) {
                    leavePause = s - leftAt < 4 * leavePause ? std::min(leavePause * 2, 64 * Pace::SEC) : Pace::SEC;
                    leftAt = s;
                    slow = 0, caught = pid;
                }
                target += toReal;
            } else if (interp) {
                ++made;
                if (mids > 1) {
                    const int64_t last = target + toReal;
                    real = false;
                    show(true);
                    for (int k = 1; k < mids; ++k) target += r, when = moment(k), again();
                    target = last;
                    real = true;
                    if (!leaveReal) show(false);
                } else if (leaveReal) {
                    real = false;
                    show(true);
                    target += toReal;
                } else pair(toReal);
            }
            real = true;
            owed = leaveReal && !skipping;
            if (owed) {
                ++skipped;
                drain.leave(s, pid);
            } else if (onGrid < 0 && (early || !interp || skipping)) show(false);
            have = true;
            if (hidden && !--hidden) {
                layers(true, true);
                if (!swapping) restart();
                swapping = false;
            }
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
    live.images = 6;  // a frame can be sent five refreshes ahead
    live.turns = !std::getenv("FG_NOTURN");
    live.init();
    live.initCompare();
    live.initHud();
    std::printf("GPU priority: %s\n", live.high ? "high" : "normal");
    if (live.tapped) {  // no mirror: the tap brings the pictures
        live.outputWindow = ANativeWindow_fromSurface(env, out);
        live.openWindow(live.outputWindow);
        return nullptr;
    }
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
    if (live.tapped) return JNI_FALSE;  // the picture covers the game only and may lie turned: the window stays a layer of its own
    if (w < 0 || h < 0 || int64_t(w) * h > Live::HUD_MAX) return JNI_FALSE;
    live.setHud(px ? env->GetDirectBufferAddress(px) : nullptr, x, y, w, h);
    return JNI_TRUE;
}

// Before open(): waits up to 3 s for the tap in SurfaceFlinger. False: no tap, use the mirror. `layer`: the app's
// layer on the main screen where Live.java can tell (Android 13 and 14), or 0 and `buffer`, the id of one it showed. `standing`: the app draws the way the panel lies.
extern "C" JNIEXPORT jboolean JNICALL Java_Live_tap(JNIEnv*, jclass, jint uid, jboolean checked, jlong buffer, jint layer, jboolean standing) {
    live.standing = standing;
    live.lowLatency = false;  // its second window knows neither the place nor the turn of the picture
    live.tapLayer = uint32_t(layer);
    return live.tapListenOn(uint32_t(uid), checked, uint64_t(buffer));
}

// Tells the broker of a change of the refresh rate within some refreshes ("SCREEN <rate>"), so that it need not wait for its next look.
// Measured from the refreshes themselves: the callback Android has for changes said nothing on a TB324ZC.
struct ScreenWatch {
    AChoreographer* c = nullptr;
    int64_t last = 0, step = 0, told = 0;  // ns
    int same = 0;

    static void tick(int64_t t, void* p) {
        auto& w = *static_cast<ScreenWatch*>(p);
        const int64_t d = t - w.last;
        w.last = t;
        if (d > 0 && std::abs(d - w.step) < w.step / 10) ++w.same;
        else w.step = d, w.same = 1;
        if (w.same == 3 && std::abs(d - w.told) > w.told / 10) {  // one or two long ones are only this thread being late
            w.told = d;
            std::printf("SCREEN %.2f\n", 1e9 / double(d));
            std::fflush(stdout);
        }
        AChoreographer_postFrameCallback64(w.c, tick, p);
    }

    static void start() {
        std::thread([] {
            ALooper_prepare(0);
            static ScreenWatch w;
            if (!(w.c = AChoreographer_getInstance())) return;
            AChoreographer_postFrameCallback64(w.c, tick, &w);
            while (ALooper_pollOnce(-1, nullptr, nullptr, nullptr) != ALOOPER_POLL_ERROR) {}
        }).detach();
    }
};

extern "C" JNIEXPORT jboolean JNICALL Java_Live_tapShown(JNIEnv*, jclass, jlong buffer) {
    return live.tapShown(uint64_t(buffer));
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
    ScreenWatch::start();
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
