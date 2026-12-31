"""Runs one plan (../motion/mplan.py) on a desktop GPU, for the tests. Synchronous, for correctness only."""
from contextlib import ExitStack
import struct

import numpy as np
import vulkan as vk

import mplan


class Host:
    def __init__(self, directory):
        self.directory = directory
        self.resources = ExitStack()

    def close(self):
        self.resources.close()

    def make(self, kind, **kw):
        info = getattr(vk, 'Vk' + kind + 'CreateInfo')(**kw)
        obj = getattr(vk, 'vkCreate' + kind)(self.device, info, None)
        self.resources.callback(getattr(vk, 'vkDestroy' + kind), self.device, obj, None)
        return obj

    def allocate(self, kind, flags, **kw):
        dev = self.device
        info = getattr(vk, 'Vk' + kind + 'CreateInfo')(**kw)
        obj = getattr(vk, 'vkCreate' + kind)(dev, info, None)
        req = getattr(vk, 'vkGet' + kind + 'MemoryRequirements')(dev, obj)
        idx = next(i for i in range(self.props.memoryTypeCount)
                   if req.memoryTypeBits & (1 << i) and self.props.memoryTypes[i].propertyFlags & flags == flags)
        mem = vk.vkAllocateMemory(dev, vk.VkMemoryAllocateInfo(allocationSize=req.size, memoryTypeIndex=idx), None)
        self.resources.callback(vk.vkFreeMemory, dev, mem, None)
        self.resources.callback(getattr(vk, 'vkDestroy' + kind), dev, obj, None)
        getattr(vk, 'vkBind' + kind + 'Memory')(dev, obj, mem, 0)
        return obj, mem

    def load(self, plan, inputs=(0, 1), output=2):
        app = vk.VkApplicationInfo(apiVersion=vk.VK_MAKE_VERSION(1, 1, 0))
        instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(pApplicationInfo=app), None)
        self.resources.callback(vk.vkDestroyInstance, instance, None)
        devices = vk.vkEnumeratePhysicalDevices(instance)
        pd = max(devices, key=lambda p: vk.vkGetPhysicalDeviceProperties(p).deviceType ==
                 vk.VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        self.name = vk.vkGetPhysicalDeviceProperties(pd).deviceName
        self.props = vk.vkGetPhysicalDeviceMemoryProperties(pd)
        queues = vk.vkGetPhysicalDeviceQueueFamilyProperties(pd)
        family = next(i for i, q in enumerate(queues) if q.queueFlags & vk.VK_QUEUE_COMPUTE_BIT)
        qi = vk.VkDeviceQueueCreateInfo(queueFamilyIndex=family, queueCount=1, pQueuePriorities=[1.0])
        features = vk.VkPhysicalDeviceFeatures(shaderStorageImageExtendedFormats=True)
        self.device = dev = vk.vkCreateDevice(pd, vk.VkDeviceCreateInfo(
            pQueueCreateInfos=[qi], pEnabledFeatures=[features]), None)
        self.resources.callback(vk.vkDestroyDevice, dev, None)
        self.queue = vk.vkGetDeviceQueue(dev, family, 0)
        cs = vk.VK_SHADER_STAGE_COMPUTE_BIT
        sampled, storage = vk.VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
        dsl = self.make('DescriptorSetLayout', pBindings=[
            vk.VkDescriptorSetLayoutBinding(binding=i, descriptorType=t, descriptorCount=1, stageFlags=cs)
            for i, t in enumerate([sampled]*4 + [storage])])
        layout = self.make('PipelineLayout', pSetLayouts=[dsl], pPushConstantRanges=[
            vk.VkPushConstantRange(stageFlags=cs, offset=0, size=128)])
        edge = vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
        sampler = self.make('Sampler', minFilter=vk.VK_FILTER_LINEAR, magFilter=vk.VK_FILTER_LINEAR,
                            addressModeU=edge, addressModeV=edge, addressModeW=edge)
        # Also allow tests of intermediate passes, whose inputs and output can have smaller grids or float formats.
        slots, offsets, nbytes = (*inputs, output), [], 0
        dtypes = (np.uint8, np.float16, np.float16)
        channels = (4, 1, 4)
        shapes = []
        for image in slots:
            fmt, w, h = plan.images[image]
            nbytes = (nbytes + 7) & ~7
            shape = (h, w, channels[fmt])
            dtype = np.dtype(dtypes[fmt])
            shapes.append((shape, dtype))
            offsets.append(nbytes)
            nbytes += h * w * channels[fmt] * dtype.itemsize
        staging, mem = self.allocate('Buffer', vk.VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     vk.VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, size=nbytes,
                                     usage=vk.VK_BUFFER_USAGE_TRANSFER_SRC_BIT | vk.VK_BUFFER_USAGE_TRANSFER_DST_BIT)
        mapped = vk.vkMapMemory(dev, mem, 0, nbytes, 0)
        self.host = [np.ndarray(shape, dtype, buffer=mapped, offset=offset)
                     for (shape, dtype), offset in zip(shapes, offsets)]
        self.resources.callback(vk.vkUnmapMemory, dev, mem)
        images, views = [], []
        rng = vk.VkImageSubresourceRange(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1)
        formats = [vk.VK_FORMAT_R8G8B8A8_UNORM, vk.VK_FORMAT_R16_SFLOAT, vk.VK_FORMAT_R16G16B16A16_SFLOAT]
        usage = (vk.VK_IMAGE_USAGE_TRANSFER_SRC_BIT | vk.VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 vk.VK_IMAGE_USAGE_STORAGE_BIT | vk.VK_IMAGE_USAGE_SAMPLED_BIT)
        for fmt, w, h in plan.images:
            im, _ = self.allocate('Image', vk.VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, imageType=vk.VK_IMAGE_TYPE_2D,
                                  format=formats[fmt], extent=vk.VkExtent3D(w, h, 1), mipLevels=1,
                                  arrayLayers=1, samples=vk.VK_SAMPLE_COUNT_1_BIT, usage=usage)
            images.append(im)
            views.append(self.make('ImageView', image=im, viewType=vk.VK_IMAGE_VIEW_TYPE_2D,
                                   format=formats[fmt], subresourceRange=rng))
        ops = [o for o in plan.ops if isinstance(o, mplan.Dispatch)]
        pool = self.make('DescriptorPool', maxSets=len(ops), pPoolSizes=[
            vk.VkDescriptorPoolSize(sampled, len(ops)*4), vk.VkDescriptorPoolSize(storage, len(ops))])
        cp = self.make('CommandPool', queueFamilyIndex=family)
        cmds = vk.vkAllocateCommandBuffers(dev, vk.VkCommandBufferAllocateInfo(
            commandPool=cp, level=vk.VK_COMMAND_BUFFER_LEVEL_PRIMARY, commandBufferCount=2))
        self.clear, self.render = cmds
        general = vk.VK_IMAGE_LAYOUT_GENERAL
        all_stages = vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT
        rw = vk.VK_ACCESS_MEMORY_READ_BIT | vk.VK_ACCESS_MEMORY_WRITE_BIT

        def barrier(cb):
            vk.vkCmdPipelineBarrier(cb, all_stages, all_stages, 0, 1,
                                    [vk.VkMemoryBarrier(srcAccessMask=rw, dstAccessMask=rw)], 0, None, 0, None)

        vk.vkBeginCommandBuffer(self.clear, vk.VkCommandBufferBeginInfo())
        for image in images:
            transition = vk.VkImageMemoryBarrier(
                oldLayout=vk.VK_IMAGE_LAYOUT_UNDEFINED, newLayout=general, dstAccessMask=rw,
                srcQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED, dstQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED,
                image=image, subresourceRange=rng)
            vk.vkCmdPipelineBarrier(self.clear, all_stages, all_stages, 0, 0, None, 0, None, 1, [transition])
            vk.vkCmdClearColorImage(self.clear, image, general, vk.VkClearColorValue(float32=[0.0]*4), 1, [rng])
        barrier(self.clear)
        vk.vkEndCommandBuffer(self.clear)

        def region(slot):
            _, w, h = plan.images[slots[slot]]
            return [vk.VkBufferImageCopy(bufferOffset=offsets[slot],
                    imageSubresource=vk.VkImageSubresourceLayers(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1),
                    imageExtent=vk.VkExtent3D(w, h, 1))]

        cb = self.render
        vk.vkBeginCommandBuffer(cb, vk.VkCommandBufferBeginInfo())
        for slot, image in enumerate(inputs):
            vk.vkCmdCopyBufferToImage(cb, staging, images[image], general, 1, region(slot))
        barrier(cb)
        pipelines = {}
        point = vk.VK_PIPELINE_BIND_POINT_COMPUTE
        for op in ops:
            if op.kernel not in pipelines:
                raw = (self.directory / (op.kernel + '.spv')).read_bytes()
                mod = self.make('ShaderModule', codeSize=len(raw), pCode=raw)
                stage = vk.VkPipelineShaderStageCreateInfo(stage=cs, module=mod, pName='main')
                spec = vk.VkComputePipelineCreateInfo(stage=stage, layout=layout)
                pipe = vk.vkCreateComputePipelines(dev, vk.VK_NULL_HANDLE, 1, [spec], None)[0]
                self.resources.callback(vk.vkDestroyPipeline, dev, pipe, None)
                pipelines[op.kernel] = pipe
            ds = vk.vkAllocateDescriptorSets(dev, vk.VkDescriptorSetAllocateInfo(
                descriptorPool=pool, pSetLayouts=[dsl]))[0]
            for i, image in [*enumerate(op.tex), (4, op.out)]:
                info = vk.VkDescriptorImageInfo(sampler=sampler, imageView=views[image], imageLayout=general)
                write = vk.VkWriteDescriptorSet(dstSet=ds, dstBinding=i, descriptorCount=1,
                          descriptorType=storage if i == 4 else sampled, pImageInfo=[info])
                vk.vkUpdateDescriptorSets(dev, 1, [write], 0, None)
            vk.vkCmdBindPipeline(cb, point, pipelines[op.kernel])
            vk.vkCmdBindDescriptorSets(cb, point, layout, 0, 1, [ds], 0, None)
            data = struct.pack('<16i16f', *op.i, *([0]*(16-len(op.i))), *op.f, *([0.]*(16-len(op.f))))
            vk.vkCmdPushConstants(cb, layout, cs, 0, 128, vk.ffi.new('char[]', data))
            vk.vkCmdDispatch(cb, (op.w+7)//8, (op.h+7)//8, 1)
            barrier(cb)
        vk.vkCmdCopyImageToBuffer(cb, images[output], general, staging, 1, region(len(inputs)))
        barrier(cb)
        vk.vkEndCommandBuffer(cb)

    def submit(self, cmd):
        vk.vkQueueSubmit(self.queue, 1, [vk.VkSubmitInfo(pCommandBuffers=[cmd])], vk.VK_NULL_HANDLE)
        vk.vkQueueWaitIdle(self.queue)

    def reset(self):
        self.submit(self.clear)

    def run(self, *inputs):
        assert len(inputs) == len(self.host) - 1
        for dst, src in zip(self.host, inputs):
            dst[...] = src
        self.submit(self.render)
        return self.host[-1].copy()
