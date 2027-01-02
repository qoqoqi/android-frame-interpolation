// Single in-flight pair. Vulkan owns the RGB buffers. Only the two HTP tensors
// cross device boundaries. No CPU access through the DMA registration mapping.
#include <android/hardware_buffer.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>

#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x)) {                                                                                    \
            fprintf(stderr, "failed: %s (%d)\n", #x, __LINE__);                                        \
            exit(1);                                                                                   \
        }                                                                                              \
    } while (0)
#define VK(x)                                                                                          \
    do {                                                                                               \
        VkResult status = (x);                                                                         \
        if (status != VK_SUCCESS) {                                                                    \
            fprintf(stderr, "%s: %d\n", #x, status);                                                   \
            exit(1);                                                                                   \
        }                                                                                              \
    } while (0)

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    AHardwareBuffer *ahb;
    void *addr;
    size_t length;
    H handle;
} Storage;

static VkInstance instance;
static VkPhysicalDevice physical;
static VkDevice device;
static uint32_t family;
static VkQueue queue;
static VkCommandPool pool;
static VkCommandBuffer cmds[2];
static VkPipeline pipelines[2];
static VkDescriptorSetLayout layout;
static VkPipelineLayout pipelineLayout;
static VkDescriptorPool descriptors;
static VkDescriptorSet set;
static VkFence fence;
static VkQueryPool timing;
static uint64_t timestampMask;
static double tickMs, gpuMs[2];
static Storage storage[4];

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags required) {
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(physical, &props);
    for (uint32_t i = 0; i < props.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (props.memoryTypes[i].propertyFlags & required) == required)
            return i;
    fprintf(stderr, "No compatible Vulkan memory type\n");
    exit(1);
}

static void allocate_buffer(Storage *s, uint32_t bytes, Tensor *tensor, const Table *api, H context) {
    VkExternalMemoryBufferCreateInfo ext = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
    VkBufferCreateInfo b = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                            .pNext = tensor ? &ext : NULL,
                            .size = bytes,
                            .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
    VK(vkCreateBuffer(device, &b, NULL, &s->buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, s->buffer, &req);
    VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                  .allocationSize = req.size};
    VkImportAndroidHardwareBufferInfoANDROID imp = {
        .sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
    if (tensor) {
        s->length = (req.size + 4095) & ~(size_t)4095;
        AHardwareBuffer_Desc desc = {.width = s->length,
                                     .height = 1,
                                     .layers = 1,
                                     .format = AHARDWAREBUFFER_FORMAT_BLOB,
                                     .usage = AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER |
                                              AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN |
                                              AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN};
        CHECK(AHardwareBuffer_allocate(&desc, &s->ahb) == 0);
        PFN_vkGetAndroidHardwareBufferPropertiesANDROID props =
            (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)vkGetDeviceProcAddr(
                device, "vkGetAndroidHardwareBufferPropertiesANDROID");
        VkAndroidHardwareBufferPropertiesANDROID p = {
            .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
        CHECK(props);
        VK(props(device, s->ahb, &p));
        CHECK(p.allocationSize >= req.size);
        imp.buffer = s->ahb;
        alloc.pNext = &imp;
        alloc.allocationSize = p.allocationSize;
        alloc.memoryTypeIndex = memory_type(req.memoryTypeBits & p.memoryTypeBits, 0);
        // Duo gralloc: validate native_handle header and first FD before use.
        const int *(*native)(const AHardwareBuffer *) =
            dlsym(RTLD_DEFAULT, "AHardwareBuffer_getNativeHandle");
        CHECK(native);
        const int *nh = native(s->ahb);
        CHECK(nh && nh[0] == 12 && nh[1] >= 1 && nh[3] >= 0);
        char path[64], target[128] = {0};
        snprintf(path, sizeof path, "/proc/self/fd/%d", nh[3]);
        CHECK(readlink(path, target, sizeof target - 1) > 0 && strstr(target, "dmabuf"));
        s->addr = mmap(NULL, s->length, PROT_READ | PROT_WRITE, MAP_SHARED, nh[3], 0);
        CHECK(s->addr != MAP_FAILED);
        struct {
            uint32_t rank;
            uint32_t *dims;
            const char *config;
            int type, kind, fd;
            void *ptr;
        } dma = {4, tensor->v.dims, NULL, UFIXED_8, 3, nh[3], s->addr};
        CHECK(api->memRegister(context, &dma, 1, &s->handle) == 0);
        tensor->v.memType = 1;
        tensor->v.buf.data = s->handle;
        tensor->v.buf.size = 0;
    } else {
        alloc.memoryTypeIndex =
            memory_type(req.memoryTypeBits,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }
    VK(vkAllocateMemory(device, &alloc, NULL, &s->memory));
    VK(vkBindBufferMemory(device, s->buffer, s->memory, 0));
    if (!tensor)
        VK(vkMapMemory(device, s->memory, 0, bytes, 0, &s->addr));
}

static void transfer(VkCommandBuffer cb, int slot, int acquire) {
    VkBufferMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : family,
        .dstQueueFamilyIndex = acquire ? family : VK_QUEUE_FAMILY_FOREIGN_EXT,
        .srcAccessMask = acquire ? 0 : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = acquire ? VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT : 0,
        .buffer = storage[slot].buffer,
        .size = VK_WHOLE_SIZE};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
                         0, NULL, 1, &barrier, 0, NULL);
}

#ifdef DIRECT_AHB
#include "direct_image.h"
#endif

static void make_pipeline(int post, const char *path) {
    FILE *file = fopen(path, "rb");
    CHECK(file && !fseek(file, 0, SEEK_END));
    long size = ftell(file);
    CHECK(size > 0 && size <= 1024 * 1024 && !(size % 4));
    rewind(file);
    uint32_t *code = malloc(size);
    CHECK(code && fread(code, 1, size, file) == (size_t)size);
    fclose(file);
    VkShaderModuleCreateInfo mi = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
    VkShaderModule module;
    VK(vkCreateShaderModule(device, &mi, NULL, &module));
    free(code);
    VkComputePipelineCreateInfo pi = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                  .module = module,
                  .pName = "main"},
        .layout = pipelineLayout};
    VK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pi, NULL, &pipelines[post]));
    vkDestroyShaderModule(device, module, NULL);
}

static void record(int post) {
    VkCommandBuffer cb = cmds[post];
    VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cb, &begin));
#ifdef DIRECT_AHB
    image_barriers(cb, post, true);
#endif
    transfer(cb, 1 + post, 1);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[post]);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &set, 0, NULL);
    if (timing) {
        vkCmdResetQueryPool(cb,timing,0,2);
        vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,timing,0);
    }
#ifdef SCENE_AA
    vkCmdDispatch(cb, (N+63)/64, 1, 1);
#else
    vkCmdDispatch(cb, post ? (W + 7) / 8 : (N + 255) / 256, post ? (HEIGHT + 7) / 8 : 1, 1);
#endif
    if (timing) vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timing,1);
    transfer(cb, 1 + post, 0);
#ifdef DIRECT_AHB
    image_barriers(cb, post, false);
#else
    if (post) {
        VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                                .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                             &host, 0, NULL, 0, NULL);
    }
#endif
    VK(vkEndCommandBuffer(cb));
}

static void submit_wait(int post) {
    VkSubmitInfo info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                         .commandBufferCount = 1,
                         .pCommandBuffers = &cmds[post]};
    VK(vkResetFences(device, 1, &fence));
    VK(vkQueueSubmit(queue, 1, &info, fence));
    VK(vkWaitForFences(device, 1, &fence, VK_TRUE, 5000000000ULL));
    if (timing) {
        uint64_t stamp[2];
        VK(vkGetQueryPoolResults(device,timing,0,2,sizeof stamp,stamp,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        gpuMs[post]=((stamp[1]-stamp[0]) & timestampMask)*tickMs;
    }
}

static void vk_setup(const Table *api, H context, Tensor *in, Tensor *out) {
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                             .apiVersion = VK_API_VERSION_1_1};
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                               .pApplicationInfo = &app};
    VK(vkCreateInstance(&ci, NULL, &instance));
    uint32_t count = 1;
    VK(vkEnumeratePhysicalDevices(instance, &count, &physical));
    CHECK(count == 1);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, NULL);
    VkQueueFamilyProperties *families = calloc(count, sizeof *families);
    CHECK(families);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families);
    for (family = 0; family < count; ++family)
        if (families[family].queueFlags & VK_QUEUE_COMPUTE_BIT)
            break;
    if (getenv("SR_TIMING")) {
        CHECK(family<count && families[family].timestampValidBits>0);
        timestampMask=UINT64_MAX >> (64-families[family].timestampValidBits);
    }
    free(families);
    CHECK(family < count);
    float priority = 1;
    VkDeviceQueueCreateInfo qc = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                  .queueFamilyIndex = family,
                                  .queueCount = 1,
                                  .pQueuePriorities = &priority};
    const char *extensions[] = {"VK_ANDROID_external_memory_android_hardware_buffer",
                                "VK_EXT_queue_family_foreign"};
    VkDeviceCreateInfo dc = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                             .queueCreateInfoCount = 1,
                             .pQueueCreateInfos = &qc,
                             .enabledExtensionCount = 2,
                             .ppEnabledExtensionNames = extensions};
    VK(vkCreateDevice(physical, &dc, NULL, &device));
    vkGetDeviceQueue(device, family, 0, &queue);
    if (getenv("SR_TIMING")) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(physical,&props);
        tickMs=props.limits.timestampPeriod/1e6;
        VkQueryPoolCreateInfo qp={.sType=VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .queryType=VK_QUERY_TYPE_TIMESTAMP,.queryCount=2};
        VK(vkCreateQueryPool(device,&qp,NULL,&timing));
    }
    VkDescriptorSetLayoutBinding bindings[4];
    for (int i = 0; i < 4; i++)
        bindings[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                                                     VK_SHADER_STAGE_COMPUTE_BIT, NULL};
#ifdef DIRECT_AHB
    bindings[0].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[3].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
#endif
    VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                          .bindingCount = 4,
                                          .pBindings = bindings};
    VK(vkCreateDescriptorSetLayout(device, &li, NULL, &layout));
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = 1,
                                     .pSetLayouts = &layout};
    VK(vkCreatePipelineLayout(device, &pl, NULL, &pipelineLayout));
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4},
#ifdef DIRECT_AHB
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1},
#endif
    };
    VkDescriptorPoolCreateInfo poolInfo = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                           .maxSets = 1,
                                           .poolSizeCount = sizeof sizes / sizeof sizes[0],
                                           .pPoolSizes = sizes};
    VK(vkCreateDescriptorPool(device, &poolInfo, NULL, &descriptors));
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                      .descriptorPool = descriptors,
                                      .descriptorSetCount = 1,
                                      .pSetLayouts = &layout};
    VK(vkAllocateDescriptorSets(device, &ai, &set));
#ifdef SCENE_AA
    uint32_t bytes[] = {sizeof(AAFrame), sizeof luma, sizeof residual, sizeof result};
#else
    uint32_t bytes[] = {sizeof rgb, sizeof luma, sizeof residual, sizeof result};
#endif
    for (int i = 0; i < 4; ++i) {
#ifdef DIRECT_AHB
        if (i == 0 || i == 3) continue;
#endif
        allocate_buffer(&storage[i], bytes[i], i == 1 ? in : i == 2 ? out : NULL, api, context);
        VkDescriptorBufferInfo bi = {storage[i].buffer, 0, bytes[i]};
        VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                      .dstSet = set,
                                      .dstBinding = i,
                                      .descriptorCount = 1,
                                      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                      .pBufferInfo = &bi};
        vkUpdateDescriptorSets(device, 1, &write, 0, NULL);
    }
    VkCommandPoolCreateInfo pc = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                  .queueFamilyIndex = family};
    VK(vkCreateCommandPool(device, &pc, NULL, &pool));
    VkCommandBufferAllocateInfo ca = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                      .commandPool = pool,
                                      .commandBufferCount = 2};
    VK(vkAllocateCommandBuffers(device, &ca, cmds));
    VkFenceCreateInfo fc = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(device, &fc, NULL, &fence));
#ifdef DIRECT_AHB
    make_pipeline(0, "direct_in.spv");
    make_pipeline(1, "direct_out.spv");
#else
    make_pipeline(0, "prepare.spv");
    make_pipeline(1, "restore.spv");
    record(0);
    record(1);
#endif
}

static void vk_close(const Table *api) {
    vkDestroyQueryPool(device,timing,NULL);
    vkDestroyFence(device, fence, NULL);
    vkDestroyCommandPool(device, pool, NULL);
    for (int i = 0; i < 2; i++)
        vkDestroyPipeline(device, pipelines[i], NULL);
    vkDestroyPipelineLayout(device, pipelineLayout, NULL);
    vkDestroyDescriptorPool(device, descriptors, NULL);
    vkDestroyDescriptorSetLayout(device, layout, NULL);
    for (int i = 0; i < 4; i++) {
        Storage *s = &storage[i];
        if (!s->buffer) continue;
        if (s->handle)
            CHECK(api->memDeRegister(&s->handle, 1) == 0);
        else
            vkUnmapMemory(device, s->memory);
        vkDestroyBuffer(device, s->buffer, NULL);
        vkFreeMemory(device, s->memory, NULL);
        if (s->ahb) {
            munmap(s->addr, s->length);
            AHardwareBuffer_release(s->ahb);
        }
    }
    vkDestroyDevice(device, NULL);
    vkDestroyInstance(instance, NULL);
}
