// Replays image based plans (../mplan.py, encoded by ../device.py) on a Vulkan compute queue.
// Plain shell executable: no root, no app, no system changes.
#include <vulkan/vulkan.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;

[[noreturn]] void die(const std::string& m) {
    std::fprintf(stderr, "error: %s\n", m.c_str());
    std::exit(1);
}

void vk(VkResult r, const char* what) {
    if (r != VK_SUCCESS) die(std::string(what) + " -> VkResult " + std::to_string(static_cast<int>(r)));
}

std::vector<uint8_t> readFile(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) die("cannot open " + path);
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> b(n > 0 ? static_cast<size_t>(n) : 0);
    if (std::fread(b.data(), 1, b.size(), f) != b.size()) die("short read " + path);
    std::fclose(f);
    return b;
}

struct Buffer {
    VkBuffer b{};
    VkDeviceMemory m{};
};

struct Gpu {
    VkInstance inst{};
    VkPhysicalDevice pd{};
    VkDevice dev{};
    VkQueue q{};
    uint32_t qf = 0, tsBits = 0;
    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceMemoryProperties mem{};
    VkCommandPool pool{};
    VkFence fence{};

    Gpu() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "fg_host";
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        vk(vkCreateInstance(&ici, nullptr, &inst), "vkCreateInstance");
        uint32_t n = 1;
        const VkResult er = vkEnumeratePhysicalDevices(inst, &n, &pd);
        if ((er != VK_SUCCESS && er != VK_INCOMPLETE) || n == 0) die("no Vulkan device");
        vkGetPhysicalDeviceProperties(pd, &props);
        vkGetPhysicalDeviceMemoryProperties(pd, &mem);
        uint32_t fn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &fn, nullptr);
        std::vector<VkQueueFamilyProperties> f(fn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &fn, f.data());
        while (qf < fn && !(f[qf].queueFlags & VK_QUEUE_COMPUTE_BIT)) ++qf;
        if (qf == fn) die("no compute queue");
        tsBits = f[qf].timestampValidBits;
        if (tsBits == 0) die("queue has no timestamps");
        const float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qci.queueFamilyIndex = qf;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        VkPhysicalDeviceFeatures have{}, want{};
        vkGetPhysicalDeviceFeatures(pd, &have);
        if (!have.shaderStorageImageExtendedFormats) die("r16f storage images unsupported");
        want.shaderStorageImageExtendedFormats = VK_TRUE;
        dci.pEnabledFeatures = &want;
        vk(vkCreateDevice(pd, &dci, nullptr, &dev), "vkCreateDevice");
        vkGetDeviceQueue(dev, qf, 0, &q);
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.queueFamilyIndex = qf;
        vk(vkCreateCommandPool(dev, &pci, nullptr, &pool), "vkCreateCommandPool");
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        vk(vkCreateFence(dev, &fci, nullptr, &fence), "vkCreateFence");
    }

    uint32_t memType(uint32_t bits, VkMemoryPropertyFlags want) const {
        for (uint32_t t = 0; t < mem.memoryTypeCount; ++t)
            if ((bits >> t & 1u) && (mem.memoryTypes[t].propertyFlags & want) == want) return t;
        die("no suitable memory type");
    }

    Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags want) {
        Buffer r;
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = size;
        bci.usage = usage;
        vk(vkCreateBuffer(dev, &bci, nullptr, &r.b), "vkCreateBuffer");
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev, r.b, &req);
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = memType(req.memoryTypeBits, want);
        vk(vkAllocateMemory(dev, &mai, nullptr, &r.m), "vkAllocateMemory");
        vk(vkBindBufferMemory(dev, r.b, r.m, 0), "vkBindBufferMemory");
        return r;
    }

    VkCommandBuffer begin() {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VkCommandBuffer cb;
        vk(vkAllocateCommandBuffers(dev, &ai, &cb), "vkAllocateCommandBuffers");
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vk(vkBeginCommandBuffer(cb, &bi), "vkBeginCommandBuffer");
        return cb;
    }

    void submit(VkCommandBuffer cb) {
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        vk(vkQueueSubmit(q, 1, &si, fence), "vkQueueSubmit");
        vk(vkWaitForFences(dev, 1, &fence, VK_TRUE, 10'000'000'000ull), "vkWaitForFences");
        vk(vkResetFences(dev, 1, &fence), "vkResetFences");
    }
};

void barrier(VkCommandBuffer cb, VkPipelineStageFlags dst, VkAccessFlags dstAccess) {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = dstAccess;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, dst, 0, 1, &mb, 0,
                         nullptr, 0, nullptr);
}

double pct(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size())))];
}

void printStats(const char* key, const std::vector<double>& v, const char* tail) {
    std::printf("\"%s\":{\"median\":%.4f,\"p95\":%.4f,\"min\":%.4f,\"max\":%.4f}%s", key, pct(v, .5), pct(v, .95),
                pct(v, 0), pct(v, 1), tail);
}

struct Op {
    int32_t type, kernel, gx, gy, tex[4], out, barrier, ntex, pad, pc[32];
};
static_assert(sizeof(Op) == 176);
struct Image {
    int32_t fmt, w, h;
    VkImage im;
    VkImageView view;
};
constexpr uint32_t NT = 4;
}  // namespace

// fg_img_host --spv dir [--repeat n] [--warmup n] [--interval-ms n] [--profile] [--tag t] case_dir plan.bin [plan.bin ...]
// case_dir holds A.rgba and B.rgba; results go to case_dir/out_<plan file name>.rgba. One JSON line per plan.
int main(int argc, char** argv) {
    std::string spv;
    int repeat = 60, warmup = 10, interval = 0;
    bool profile = false;
    std::vector<std::string> pos;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) die("missing value for " + a);
            return argv[++i];
        };
        if (a == "--spv") spv = next();
        else if (a == "--repeat") repeat = std::atoi(next().c_str());
        else if (a == "--warmup") warmup = std::atoi(next().c_str());
        else if (a == "--interval-ms") interval = std::atoi(next().c_str());
        else if (a == "--profile") profile = true;
        else if (a.rfind("--", 0) == 0) die("unknown option " + a);
        else pos.push_back(a);
    }
    if (pos.size() < 2 || repeat < 1 || warmup < 0) die("usage: fg_img_host --spv dir case_dir plan.bin ...");
    Gpu g;
    const std::string dir = pos[0];
    const auto inA = readFile(dir + "/A.rgba"), inB = readFile(dir + "/B.rgba");

    VkDescriptorSetLayoutBinding lb[NT + 1];
    for (uint32_t k = 0; k <= NT; ++k)
        lb[k] = {k, k < NT ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    lci.bindingCount = NT + 1;
    lci.pBindings = lb;
    VkDescriptorSetLayout dsl;
    vk(vkCreateDescriptorSetLayout(g.dev, &lci, nullptr, &dsl), "vkCreateDescriptorSetLayout");
    VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &dsl;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    VkPipelineLayout layout;
    vk(vkCreatePipelineLayout(g.dev, &plci, nullptr, &layout), "vkCreatePipelineLayout");
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler smp;
    vk(vkCreateSampler(g.dev, &sci, nullptr, &smp), "vkCreateSampler");
    std::map<std::string, VkPipeline> pipes;

    for (size_t pi = 1; pi < pos.size(); ++pi) {
        const auto file = readFile(pos[pi]);
        int32_t h[7];  // magic, version, W, H, kernels, images, ops
        if (file.size() < sizeof h) die("plan too small");
        std::memcpy(h, file.data(), sizeof h);
        if (std::memcmp(h, "FGI1", 4) != 0 || h[1] != 1) die("not a version 1 image plan");
        const size_t nk = size_t(h[4]), ni = size_t(h[5]), no = size_t(h[6]);
        if (nk > 64 || ni < 3 || ni > 4096 || no > 100000 || file.size() != sizeof h + nk * 32 + ni * 12 + no * sizeof(Op)) die("bad plan size");
        const uint8_t* q = file.data() + sizeof h;
        std::vector<std::string> kn;
        for (size_t k = 0; k < nk; ++k, q += 32) kn.emplace_back(reinterpret_cast<const char*>(q));
        std::vector<Image> img(ni);
        for (auto& m : img) { std::memcpy(&m, q, 12); q += 12; }
        std::vector<Op> ops(no);
        std::memcpy(ops.data(), q, no * sizeof(Op));
        const uint32_t W = uint32_t(h[2]), H = uint32_t(h[3]);
        const VkDeviceSize px = VkDeviceSize(W) * H * 4;
        if (inA.size() != px || inB.size() != px) die("input size does not match the plan");

        std::vector<VkDeviceMemory> mems;
        VkDeviceSize used = 0;
        const VkImageSubresourceRange rng{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        for (size_t k = 0; k < ni; ++k) {
            auto& m = img[k];
            const VkFormat f = m.fmt == 0 ? VK_FORMAT_R8G8B8A8_UNORM : m.fmt == 1 ? VK_FORMAT_R16_SFLOAT : VK_FORMAT_R16G16B16A16_SFLOAT;
            VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ci.imageType = VK_IMAGE_TYPE_2D;
            ci.format = f;
            ci.extent = {uint32_t(m.w), uint32_t(m.h), 1};
            ci.mipLevels = ci.arrayLayers = 1;
            ci.samples = VK_SAMPLE_COUNT_1_BIT;
            ci.tiling = VK_IMAGE_TILING_OPTIMAL;
            ci.usage = k < 2 ? VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                             : VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (k == 2 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
            vk(vkCreateImage(g.dev, &ci, nullptr, &m.im), "vkCreateImage");
            VkMemoryRequirements rq;
            vkGetImageMemoryRequirements(g.dev, m.im, &rq);
            VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            mai.allocationSize = rq.size;
            used += rq.size;
            mai.memoryTypeIndex = g.memType(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            mems.emplace_back();
            vk(vkAllocateMemory(g.dev, &mai, nullptr, &mems.back()), "vkAllocateMemory(image)");
            vk(vkBindImageMemory(g.dev, m.im, mems.back(), 0), "vkBindImageMemory");
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = m.im;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = f;
            vi.subresourceRange = rng;
            vk(vkCreateImageView(g.dev, &vi, nullptr, &m.view), "vkCreateImageView");
        }
        const Buffer stg = g.buffer(3 * px, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        void* mp = nullptr;
        vk(vkMapMemory(g.dev, stg.m, 0, VK_WHOLE_SIZE, 0, &mp), "vkMapMemory");
        auto* host = static_cast<uint8_t*>(mp);
        std::memcpy(host, inA.data(), px);
        std::memcpy(host + px, inB.data(), px);

        uint32_t nd = 0;
        for (const auto& o : ops) nd += o.type == 0;
        const VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NT * nd}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, nd}};
        VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.maxSets = nd;
        dpi.poolSizeCount = 2;
        dpi.pPoolSizes = ps;
        VkDescriptorPool dp;
        vk(vkCreateDescriptorPool(g.dev, &dpi, nullptr, &dp), "vkCreateDescriptorPool");

        auto imageBarrier = [&](VkCommandBuffer cb, VkImage im, VkImageLayout from, VkImageLayout to) {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = im;
            b.subresourceRange = rng;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        };
        auto region = [&](VkDeviceSize off) {
            VkBufferImageCopy c{};
            c.bufferOffset = off;
            c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            c.imageExtent = {W, H, 1};
            return c;
        };
        VkCommandBuffer up = g.begin();
        for (size_t k = 0; k < ni; ++k)
            imageBarrier(up, img[k].im, VK_IMAGE_LAYOUT_UNDEFINED, k < 2 ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL);
        for (size_t k = 2; k < ni; ++k) {  // history starts at zero
            const VkClearColorValue zero{};
            vkCmdClearColorImage(up, img[k].im, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &rng);
            imageBarrier(up, img[k].im, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        }
        for (size_t k = 0; k < 2; ++k) {
            const auto c = region(k * px);
            vkCmdCopyBufferToImage(up, stg.b, img[k].im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
            imageBarrier(up, img[k].im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        vk(vkEndCommandBuffer(up), "end(up)");
        g.submit(up);

        std::vector<std::string> names;
        for (const auto& o : ops) {
            if (o.type == 1) { if (!profile) names.emplace_back(reinterpret_cast<const char*>(o.pc)); }
            else if (profile) names.push_back(kn.at(size_t(o.kernel)) + ":" + std::to_string(o.gx) + "x" + std::to_string(o.gy));
        }
        const uint32_t nq = uint32_t(names.size()) + 1;
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = nq;
        VkQueryPool qp;
        vk(vkCreateQueryPool(g.dev, &qi, nullptr, &qp), "vkCreateQueryPool");

        VkCommandBuffer run = g.begin();
        vkCmdResetQueryPool(run, qp, 0, nq);
        vkCmdWriteTimestamp(run, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 0);
        uint32_t qn = 1;
        for (const auto& o : ops) {
            if (o.type == 1) {
                if (!profile) vkCmdWriteTimestamp(run, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, qn++);
                continue;
            }
            const std::string& name = kn.at(size_t(o.kernel));
            VkPipeline& pipe = pipes[name];
            if (!pipe) {
                const auto code = readFile(spv + "/" + name + ".spv");
                std::vector<uint32_t> words(code.size() / 4);
                std::memcpy(words.data(), code.data(), words.size() * 4);
                VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
                mi.codeSize = words.size() * 4;
                mi.pCode = words.data();
                VkShaderModule mod;
                vk(vkCreateShaderModule(g.dev, &mi, nullptr, &mod), "vkCreateShaderModule");
                VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
                ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
                ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
                ci.stage.module = mod;
                ci.stage.pName = "main";
                ci.layout = layout;
                vk(vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &ci, nullptr, &pipe), name.c_str());
                vkDestroyShaderModule(g.dev, mod, nullptr);
            }
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = dp;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &dsl;
            VkDescriptorSet ds;
            vk(vkAllocateDescriptorSets(g.dev, &ai, &ds), "vkAllocateDescriptorSets");
            VkDescriptorImageInfo ii[NT + 1];
            VkWriteDescriptorSet wr[NT + 1];
            const uint32_t n = uint32_t(o.ntex);
            if (n > NT) die("too many textures");
            for (uint32_t k = 0; k <= n; ++k) {
                const size_t id = size_t(k < n ? o.tex[k] : o.out);
                ii[k] = {smp, img.at(id).view, id < 2 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL};
                wr[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                wr[k].dstSet = ds;
                wr[k].dstBinding = k < n ? k : NT;
                wr[k].descriptorCount = 1;
                wr[k].descriptorType = lb[wr[k].dstBinding].descriptorType;
                wr[k].pImageInfo = &ii[k];
            }
            vkUpdateDescriptorSets(g.dev, n + 1, wr, 0, nullptr);
            vkCmdBindPipeline(run, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
            vkCmdBindDescriptorSets(run, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &ds, 0, nullptr);
            vkCmdPushConstants(run, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 128, o.pc);
            vkCmdDispatch(run, uint32_t(o.gx), uint32_t(o.gy), 1);
            if (o.barrier || profile)
                barrier(run, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT);
            if (profile) vkCmdWriteTimestamp(run, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, qn++);
        }
        vk(vkEndCommandBuffer(run), "end(run)");
        VkCommandBuffer down = g.begin();
        const auto dc = region(2 * px);
        vkCmdCopyImageToBuffer(down, img[2].im, VK_IMAGE_LAYOUT_GENERAL, stg.b, 1, &dc);
        barrier(down, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
        vk(vkEndCommandBuffer(down), "end(down)");

        const uint64_t mask = g.tsBits >= 64 ? ~0ull : (1ull << g.tsBits) - 1;
        std::vector<std::vector<double>> st(names.size());
        std::vector<double> total, wall;
        std::vector<uint64_t> ts(nq);
        auto due = Clock::now();
        for (int r = 0; r < warmup + repeat; ++r) {
            if (interval > 0) {
                due += std::chrono::milliseconds(interval);
                std::this_thread::sleep_until(due);
            }
            const auto t0 = Clock::now();
            g.submit(run);
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            vk(vkGetQueryPoolResults(g.dev, qp, 0, nq, nq * 8, ts.data(), 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT), "query");
            if (r < warmup) continue;
            auto d = [&](uint32_t x, uint32_t y) { return double((ts[y] - ts[x]) & mask) * g.props.limits.timestampPeriod / 1e6; };
            for (uint32_t k = 0; k + 1 < nq; ++k) st[k].push_back(d(k, k + 1));
            total.push_back(d(0, nq - 1));
            wall.push_back(ms);
        }
        g.submit(down);
        const size_t slash = pos[pi].find_last_of('/');
        const std::string base = pos[pi].substr(slash == std::string::npos ? 0 : slash + 1), of = dir + "/out_" + base + ".rgba";
        FILE* f = std::fopen(of.c_str(), "wb");
        if (!f || std::fwrite(host + 2 * px, 1, px, f) != px || std::fclose(f) != 0) die("cannot write " + of);
        std::printf("{\"plan\":\"%s\",\"case\":\"%s\",\"device\":\"%s\",\"dispatches\":%u,\"image_mib\":%.1f,", base.c_str(), dir.c_str(),
                    g.props.deviceName, nd, double(used) / 1048576.0);
        printStats("gpu_ms", total, ",");
        printStats("wall_ms", wall, ",\"stages\":[");
        for (size_t k = 0; k < names.size(); ++k) std::printf("%s[\"%s\",%.4f]", k ? "," : "", names[k].c_str(), pct(st[k], .5));
        std::printf("]}\n");
        std::fflush(stdout);

        vkDeviceWaitIdle(g.dev);
        const VkCommandBuffer cbs[3] = {up, run, down};
        vkFreeCommandBuffers(g.dev, g.pool, 3, cbs);
        vkDestroyQueryPool(g.dev, qp, nullptr);
        vkDestroyDescriptorPool(g.dev, dp, nullptr);
        for (auto& m : img) { vkDestroyImageView(g.dev, m.view, nullptr); vkDestroyImage(g.dev, m.im, nullptr); }
        for (auto m : mems) vkFreeMemory(g.dev, m, nullptr);
        vkDestroyBuffer(g.dev, stg.b, nullptr);
        vkFreeMemory(g.dev, stg.m, nullptr);
    }
    return 0;
}
