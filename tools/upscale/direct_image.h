// Imported RGBA images stay alive across frames. The Java owner waits on
// acquire fences, while Vulkan completes ownership release before queueing.
#include <android/hardware_buffer_jni.h>
#include <stdbool.h>

typedef struct {
    uint64_t id;
    AHardwareBuffer *ahb;
    VkImage image;
    VkImageView view;
    VkDeviceMemory memory;
} Imported;

static Imported cache[2][16], *current[2];
static VkSampler sampler;

static Imported *import_rgba(AHardwareBuffer *ahb, int output) {
    uint64_t id;
    CHECK(ahb && AHardwareBuffer_getId(ahb,&id)==0);
    Imported *slot=NULL;
    for (unsigned i=0;i<16;i++) {
        Imported *p=&cache[output][i];
        if (p->ahb && p->id==id) return p;
        if (!p->ahb && !slot) slot=p;
    }
    CHECK(slot);
    AHardwareBuffer_Desc desc;
    AHardwareBuffer_describe(ahb,&desc);
    CHECK(desc.width==OW && desc.height==OH && desc.layers==1);
    VkAndroidHardwareBufferFormatPropertiesANDROID fmt={
        .sType=VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
    VkAndroidHardwareBufferPropertiesANDROID props={
        .sType=VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID,.pNext=&fmt};
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID query=(PFN_vkGetAndroidHardwareBufferPropertiesANDROID)
        vkGetDeviceProcAddr(device,"vkGetAndroidHardwareBufferPropertiesANDROID");
    CHECK(query);
    VK(query(device,ahb,&props));
    fprintf(stderr,"direct output=%d id=%llu format=%d usage=%llx features=%x\n",output,
            (unsigned long long)id,fmt.format,(unsigned long long)desc.usage,fmt.formatFeatures);
    CHECK(fmt.format==VK_FORMAT_R8G8B8A8_UNORM);
    CHECK(fmt.formatFeatures & (output ? VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT : VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT));
    VkExternalMemoryImageCreateInfo ext={.sType=VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
    VkImageCreateInfo ci={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.pNext=&ext,
        .imageType=VK_IMAGE_TYPE_2D,.format=fmt.format,.extent={OW,OH,1},.mipLevels=1,.arrayLayers=1,
        .samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=output ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT};
    VK(vkCreateImage(device,&ci,NULL,&slot->image));
    VkMemoryDedicatedAllocateInfo dedicated={.sType=VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .image=slot->image};
    VkImportAndroidHardwareBufferInfoANDROID imp={
        .sType=VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
        .pNext=&dedicated,.buffer=ahb};
    VkMemoryAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.pNext=&imp,
        .allocationSize=props.allocationSize,.memoryTypeIndex=memory_type(props.memoryTypeBits,0)};
    VK(vkAllocateMemory(device,&ai,NULL,&slot->memory));
    VK(vkBindImageMemory(device,slot->image,slot->memory,0));
    VkImageViewCreateInfo vi={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=slot->image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=fmt.format,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VK(vkCreateImageView(device,&vi,NULL,&slot->view));
    AHardwareBuffer_acquire(ahb);
    slot->id=id;
    slot->ahb=ahb;
    return slot;
}

static void bind_image(int output, AHardwareBuffer *ahb) {
    current[output]=import_rgba(ahb,output);
    VkDescriptorImageInfo info={output ? VK_NULL_HANDLE : sampler,current[output]->view,
                                VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet write={.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,
        .dstBinding=output ? 3 : 0,.descriptorCount=1,.pImageInfo=&info,
        .descriptorType=output ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
    vkUpdateDescriptorSets(device,1,&write,0,NULL);
}

static void image_barriers(VkCommandBuffer cb,int post,bool acquire) {
    if (post != 0 && acquire) return;
    if (post == 0 && !acquire) return;
    VkImageMemoryBarrier b[2];
    for(int i=0;i<2;i++) {
        VkAccessFlags access=i ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT;
        b[i]=(VkImageMemoryBarrier){.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask=acquire ? 0 : access,.dstAccessMask=acquire ? access : 0,
            .oldLayout=acquire && i ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL,
            .newLayout=VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex=acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : family,
            .dstQueueFamilyIndex=acquire ? family : VK_QUEUE_FAMILY_FOREIGN_EXT,
            .image=current[i]->image,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    }
    vkCmdPipelineBarrier(cb,acquire ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        acquire ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0,0,NULL,0,NULL,2,b);
}

static void close_images(void) {
    vkDestroySampler(device,sampler,NULL);
    for(int j=0;j<2;j++) for(int i=0;i<16;i++) {
        Imported *p=&cache[j][i];
        if (!p->ahb) continue;
        vkDestroyImageView(device,p->view,NULL);
        vkDestroyImage(device,p->image,NULL);
        vkFreeMemory(device,p->memory,NULL);
        AHardwareBuffer_release(p->ahb);
    }
}
