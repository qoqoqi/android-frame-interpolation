"""Desktop runner for a drop-in file: does with its shaders what a program with LSFG 3.1 frame generation does.

What is run, in which order and on which images follows the MIT-licensed lsfg-vk for Android (THIRD_PARTY.md),
https://github.com/GameNative/lsfg-vk-android at 437208a, framegen/: v3.1p_src and v3.1_src, context.cpp for the graph and
shaders/*.cpp for the images, samplers and group counts of each pass, src/pool/resourcepool.cpp for the settings. The bindings
are in slots.py. The file is read by Microsoft's description of the PE format.

READ_AS=eden (default), rf or gamenative picks the set of shaders by the numbers which that program looks for. For gamenative
DXBC_TRANSLATOR has to be a command that turns each given X.dxbc into X.spv as that program does, and GAMENATIVE_MIPMAPS may
name the SPIR-V that it uses for slot 255 instead of ours. QUALITY=1 runs the graph of the quality setting."""
from collections import namedtuple
from contextlib import ExitStack
from functools import lru_cache
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import tempfile

import numpy as np
import vulkan as vk

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import oracle_vk
from slots import OFFSET, OFFSET_DXBC, OFFSET_RF, QUALITY, SLOTS

READ_AS = {'eden': OFFSET, 'rf': OFFSET_RF, 'gamenative': OFFSET_DXBC}
RT_RCDATA = 10
CYCLE = 6  # the two pictures take turns and so do the three sets of features: after six frames everything is as before
SAMPLERS = {'beta0': ['white'], 'match': ['white', 'edge'], 'delta5': ['white', 'edge'], 'gamma4': ['plain', 'edge'],
            'delta4': ['plain', 'edge'], 'delta9': ['plain', 'edge'], 'generate': ['plain', 'edge']}  # 'plain' alone for the others
GROUP = {'mipmaps': 64, 'beta4': 32, 'generate': 16}  # pixels of the first written image per work group; 8 for the others
GENERAL = vk.VK_IMAGE_LAYOUT_GENERAL
COLOR = vk.VkImageSubresourceRange(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1)
Image = namedtuple('Image', 'view image w h')


def read(data):
    """The RT_RCDATA resources of a PE file: {number: bytes}."""
    def get(form, at): return struct.unpack_from('<' + form, data, at)
    if data[:2] != b'MZ': raise ValueError('not a Windows file')
    header, = get('I', 0x3c)
    if data[header:header + 4] != b'PE\0\0': raise ValueError('not a PE file')
    section_count, optional_size = get('H', header + 6)[0], get('H', header + 20)[0]
    wide = get('H', header + 24)[0] == 0x20b  # PE32+
    resource_rva, _ = get('II', header + 24 + (112 if wide else 96) + 2 * 8)  # the third data directory
    sections = [get('IIII', header + 24 + optional_size + 40 * i + 8) for i in range(section_count)]  # size, address, size in the file, place there

    def place(rva):
        for size, address, stored, start in sections:
            if 0 <= rva - address < max(size, stored): return start + rva - address
        raise ValueError(f'address {rva:#x} is in no section')
    top = place(resource_rva)

    def children(directory):
        named, numbered = get('HH', top + directory + 12)
        for i in range(named + numbered):
            key, child = get('II', top + directory + 16 + 8 * i)
            yield key, child & 0x7fffffff  # the highest bit says directory or leaf; the depth says it too
    out = {}
    for kind, numbers in children(0):
        for number, languages in children(numbers) if kind == RT_RCDATA else ():
            _, leaf = next(children(languages))
            rva, size = get('II', top + leaf)
            start = place(rva)
            if start + size > len(data): raise ValueError(f'resource {number} goes past the end')
            out[number] = data[start:start + size]
    return out


@lru_cache(None)
def translate(codes):
    """DXBC to SPIR-V."""
    with tempfile.TemporaryDirectory() as td:
        files = [Path(td) / f'{i}.dxbc' for i in range(len(codes))]
        for f, c in zip(files, codes): f.write_bytes(c)
        subprocess.run([*shlex.split(os.environ['DXBC_TRANSLATOR']), *map(str, files)], check=True)
        return [f.with_suffix('.spv').read_bytes() for f in files]


def numbered(code, count, as_they_come):
    """SPIR-V with its bindings numbered 0, 1, 2 ...: as lsfg-vk does it with a translated shader (src/extract/trans.cpp), in the
    order in which the module names them; otherwise their own order stays and only gaps close."""
    words = np.frombuffer(code, '<u4').copy()
    if words[0] != 0x07230203: raise ValueError('no SPIR-V')
    at, sets, found = 5, {}, []
    while at < len(words) and words[at] & 0xffff != 54:  # OpFunction: no decorations from here on
        if words[at] & 0xffff == 71:  # OpDecorate target decoration value
            target, decoration = int(words[at + 1]), words[at + 2]
            if decoration == 34: sets[target] = int(words[at + 3])
            if decoration == 33: found.append((target, int(words[at + 3]), at + 3))
        at += int(words[at] >> 16)
    if len(found) != count: raise ValueError(f'{len(found)} bindings instead of {count}')
    if not as_they_come: found.sort(key=lambda b: (sets.get(b[0], 0), b[1]))
    words[[where for _, _, where in found]] = range(count)
    return words.tobytes()


def shaders(data, offset, slots):
    found = read(data)
    codes = {name: found[number + offset] for number, (name, _) in slots.items()}
    dxbc = [name for name, code in codes.items() if code[:4] == b'DXBC']
    own = Path(os.environ['GAMENATIVE_MIPMAPS']).read_bytes() if offset == OFFSET_DXBC and 'GAMENATIVE_MIPMAPS' in os.environ else None
    if dxbc: codes.update(zip(dxbc, translate(tuple(codes[name] for name in dxbc))))
    codes = {name: numbered(codes[name], len(kinds), offset == OFFSET_DXBC) for name, kinds in slots.values() if name != 'mipmaps' or own is None}
    return codes if own is None else {**codes, 'mipmaps': own}  # that one is taken as it is


class Chain(oracle_vk.Host):
    """run(a, b) gives the generated pictures between a and b. Consecutive calls share a frame, as in a game."""
    def __init__(self, data, w=1920, h=1080, flow=1.0, generations=1, offset=None, quality=None):
        if offset is None: offset = READ_AS[os.environ.get('READ_AS', 'eden')]
        if quality is None: quality = 'QUALITY' in os.environ
        slots = QUALITY if quality else SLOTS
        self.kinds, self.code = dict(slots.values()), shaders(data, offset, slots)
        self.n = 2 if quality else 1  # images where the performance setting has one
        self.w, self.h, self.flow, self.generations = w, h, flow, generations
        self.resources = ExitStack()
        self.open()
        self.images, self.pipes, self.sets, self.buffers = [], {}, {}, {}
        types = (vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, vk.VK_DESCRIPTOR_TYPE_SAMPLER, vk.VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE)
        self.types = dict(zip('USIO', types))
        self.pool = self.make('DescriptorPool', maxSets=2048, pPoolSizes=[vk.VkDescriptorPoolSize(t, 8192) for t in types])
        border, edge = vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
        black, white = vk.VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, vk.VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE
        self.samplers = {name: self.make('Sampler', minFilter=vk.VK_FILTER_LINEAR, magFilter=vk.VK_FILTER_LINEAR, addressModeU=mode, addressModeV=mode,
                                         addressModeW=mode, borderColor=color)
                         for name, mode, color in (('plain', border, black), ('white', border, white), ('edge', edge, black))}
        self.make_images()
        self.exchange()
        self.commands = {}
        self.reset()

    # Vulkan

    def open(self):
        app = vk.VkApplicationInfo(apiVersion=vk.VK_MAKE_VERSION(1, 3, 0))
        instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(pApplicationInfo=app), None)
        self.resources.callback(vk.vkDestroyInstance, instance, None)
        gpus = [(vk.vkGetPhysicalDeviceProperties(g), g) for g in vk.vkEnumeratePhysicalDevices(instance)]
        properties, gpu = next((x for x in gpus if x[0].deviceType == vk.VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU), gpus[0])
        self.name, self.period = properties.deviceName, properties.limits.timestampPeriod
        self.props = vk.vkGetPhysicalDeviceMemoryProperties(gpu)
        family = [bool(q.queueFlags & vk.VK_QUEUE_COMPUTE_BIT) for q in vk.vkGetPhysicalDeviceQueueFamilyProperties(gpu)].index(True)
        # null descriptors for the images that the first pass does not have; the rest is what the translated shaders ask for
        wanted = vk.VkPhysicalDeviceRobustness2FeaturesEXT(nullDescriptor=True)
        wanted = vk.VkPhysicalDeviceShaderFloat16Int8Features(pNext=wanted, shaderFloat16=True)
        wanted = vk.VkPhysicalDeviceVulkanMemoryModelFeatures(pNext=wanted, vulkanMemoryModel=True)
        self.device = vk.vkCreateDevice(gpu, vk.VkDeviceCreateInfo(
            pNext=wanted, pQueueCreateInfos=[vk.VkDeviceQueueCreateInfo(queueFamilyIndex=family, queueCount=1, pQueuePriorities=[1.0])],
            ppEnabledExtensionNames=['VK_EXT_robustness2', 'VK_KHR_shader_float16_int8', 'VK_KHR_vulkan_memory_model', 'VK_KHR_shader_float_controls'],
            pEnabledFeatures=[vk.VkPhysicalDeviceFeatures(shaderStorageImageWriteWithoutFormat=True)]), None)
        self.resources.callback(vk.vkDestroyDevice, self.device, None)
        self.queue = vk.vkGetDeviceQueue(self.device, family, 0)
        self.command_pool = self.make('CommandPool', queueFamilyIndex=family)

    def image(self, w, h, form=vk.VK_FORMAT_R8G8B8A8_UNORM):
        w, h = max(w, 1), max(h, 1)
        use = vk.VK_IMAGE_USAGE_STORAGE_BIT | vk.VK_IMAGE_USAGE_SAMPLED_BIT | vk.VK_IMAGE_USAGE_TRANSFER_SRC_BIT | vk.VK_IMAGE_USAGE_TRANSFER_DST_BIT
        image, _ = self.allocate('Image', vk.VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, imageType=vk.VK_IMAGE_TYPE_2D, format=form, mipLevels=1, arrayLayers=1,
                                 extent=vk.VkExtent3D(w, h, 1), samples=vk.VK_SAMPLE_COUNT_1_BIT, usage=use)
        view = self.make('ImageView', image=image, viewType=vk.VK_IMAGE_VIEW_TYPE_2D, format=form, subresourceRange=COLOR)
        self.images.append(Image(view, image, w, h))
        return self.images[-1]

    def settings(self, time, first, first_s):
        """ConstantBuffer: offset (2), first_iter, first_iter_s, colour kind, HDR, inverse of the flow scale, time, UI threshold, 3 unused."""
        key = time, first, first_s
        if key not in self.buffers:
            data = struct.pack('<6I3f12x', 0, 0, first, first_s, 0, 0, 1 / self.flow, time, .5)
            host = vk.VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk.VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
            self.buffers[key], memory = self.allocate('Buffer', host, size=len(data), usage=vk.VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)
            vk.vkMapMemory(self.device, memory, 0, len(data), 0)[:] = data
            vk.vkUnmapMemory(self.device, memory)
        return self.buffers[key]

    def pipeline(self, name):
        if name not in self.pipes:
            stage = vk.VK_SHADER_STAGE_COMPUTE_BIT
            layout = self.make('DescriptorSetLayout', pBindings=[
                vk.VkDescriptorSetLayoutBinding(binding=i, descriptorType=self.types[k[0]], descriptorCount=1, stageFlags=stage) for i, k in enumerate(self.kinds[name])])
            pipeline_layout = self.make('PipelineLayout', pSetLayouts=[layout])
            module = self.make('ShaderModule', codeSize=len(self.code[name]), pCode=self.code[name])
            shader = vk.VkPipelineShaderStageCreateInfo(stage=stage, module=module, pName='main')  # a name of its own: the binding keeps no copy
            info = vk.VkComputePipelineCreateInfo(stage=shader, layout=pipeline_layout)
            pipe, = vk.vkCreateComputePipelines(self.device, vk.VK_NULL_HANDLE, 1, [info], None)
            self.resources.callback(vk.vkDestroyPipeline, self.device, pipe, None)
            self.pipes[name] = pipe, pipeline_layout, layout
        return self.pipes[name]

    def bind(self, name, read, written, time=0.0, first=False, first_s=False):
        """One pass, ready to be recorded: (pipeline, its layout, descriptor set, groups). None among `read` is an image that does not exist yet."""
        key = name, *read, *written, time, first, first_s
        if key in self.sets: return self.sets[key]
        pipe, pipeline_layout, layout = self.pipeline(name)
        info = vk.VkDescriptorSetAllocateInfo(descriptorPool=self.pool, pSetLayouts=[layout])
        place = vk.vkAllocateDescriptorSets(self.device, info)[0]
        images = [dict(pImageInfo=[vk.VkDescriptorImageInfo(imageView=x.view if x else vk.VK_NULL_HANDLE, imageLayout=GENERAL)]) for x in (*read, *written)]
        samplers = [dict(pImageInfo=[vk.VkDescriptorImageInfo(sampler=self.samplers[s])]) for s in SAMPLERS.get(name, ['plain'])]
        kinds = self.kinds[name]
        buffers = [dict(pBufferInfo=[vk.VkDescriptorBufferInfo(buffer=self.settings(time, first, first_s), offset=0, range=48)])] if 'U' in kinds else []
        items = [*buffers, *samplers, *images]
        reads = sum(k == 'I' for k in kinds)
        assert len(items) == len(kinds) and len(read) == reads, (name, len(items), len(read), kinds)
        for i, (kind, item) in enumerate(zip(kinds, items)):
            write = vk.VkWriteDescriptorSet(dstSet=place, dstBinding=i, descriptorCount=1, descriptorType=self.types[kind[0]], **item)
            vk.vkUpdateDescriptorSets(self.device, 1, [write], 0, None)
        size = GROUP.get(name, 8)
        self.sets[key] = pipe, pipeline_layout, place, (-(-written[0].w // size), -(-written[0].h // size))
        return self.sets[key]

    # The graph

    def make_images(self):
        n, byte, vector = self.n, vk.VK_FORMAT_R8_UNORM, vk.VK_FORMAT_R16G16B16A16_SFLOAT
        def some(count, size): return [self.image(*size) for _ in range(count)]
        self.pictures = some(2, (self.w, self.h))
        self.out = some(self.generations, (self.w, self.h))
        fw, fh = int(self.w * self.flow), int(self.h * self.flow)
        self.mips = [self.image(fw >> i, fh >> i, byte) for i in range(7)]
        self.features, self.alpha = [], []  # of each level: three sets for the last three frames; what is in between
        for mip in self.mips:
            half = (mip.w + 1) // 2, (mip.h + 1) // 2
            quarter = (half[0] + 1) // 2, (half[1] + 1) // 2
            self.alpha.append((some(n, half), some(n, half), some(2 * n, quarter)))
            self.features.append([some(2 * n, quarter) for _ in range(3)])
        sizes = [(f[0][0].w, f[0][0].h) for f in self.features]
        self.beta = some(2, sizes[0]), some(2, sizes[0])
        self.mask = [self.image(sizes[0][0] >> i, sizes[0][1] >> i, byte) for i in range(6)]
        # of the levels, small to large: work images and results of the main search (gamma) and of the second one (delta)
        self.gamma = [(some(n + 2, sizes[level]), some(2 * n, sizes[level]), self.image(*sizes[level], vector)) for level in range(6, -1, -1)]
        self.delta = [(some(n + 2, sizes[level]), some(2 * n, sizes[level]), self.image(*sizes[level], vector), self.image(*sizes[level], vector)) for level in (2, 1, 0)]

    def prepare(self, frame):
        """The passes over a new picture, in steps; the passes of one step do not depend on each other."""
        now, before, oldest = (frame - k for k in range(3))
        yield [self.bind('mipmaps', [self.pictures[now % 2]], self.mips)]
        levels = list(zip(self.mips, self.alpha, self.features))
        yield [self.bind('alpha0', [mip], a) for mip, (a, _, _), _ in levels]
        yield [self.bind('alpha1', a, b) for _, (a, b, _), _ in levels]
        yield [self.bind('alpha2', b, c) for _, (_, b, c), _ in levels]
        yield [self.bind('alpha3', c, sets[now % 3]) for _, (_, _, c), sets in levels]
        a, b = self.beta
        yield [self.bind('beta0', [x for f in (oldest, before, now) for x in self.features[0][f % 3]], a)]
        yield [self.bind('beta1', a, b)]
        yield [self.bind('beta2', b, a)]
        yield [self.bind('beta3', a, b)]
        yield [self.bind('beta4', b, self.mask, .5)]

    def between(self, frame, k):
        """The passes for generated picture k before a new picture, one after the other."""
        time, n = (k + 1) / (self.generations + 1), self.n
        vectors = second = extra = None  # what the level before found
        for step in range(7):
            level = 6 - step
            pair = self.features[level][(frame - 1) % 3] + self.features[level][frame % 3]
            how = dict(time=time, first=step == 0)
            a, b, found = self.gamma[step]
            yield self.bind('match', [*pair, vectors], a[:3], **how)
            yield self.bind('gamma1', a[:3], b)
            yield self.bind('gamma2', b, a[:2 * n])
            yield self.bind('gamma3', a[:2 * n], b)
            yield self.bind('gamma4', [*b, vectors, self.mask[min(level, 5)]], [found], **how)
            if step >= 4:
                if step == 4: vectors = None  # the second search starts here and gets nothing from the main one yet
                how = dict(time=time, first_s=step == 4)
                a, b, found_second, found_extra = self.delta[step - 4]
                yield self.bind('match', [*pair, vectors], a[:3], **how)
                yield self.bind('delta1', a[:3], b)
                yield self.bind('delta2', b, a[:2 * n])
                yield self.bind('delta3', a[:2 * n], b)
                yield self.bind('delta4', [*b, vectors, self.mask[level]], [found_second], **how)
                yield self.bind('delta5', [*pair, vectors, second], b[:n], **how)
                yield self.bind('delta6', b[:n], a[:n])
                yield self.bind('delta7', a[:n], b[:n])
                yield self.bind('delta8', b[:n], a[:n])
                yield self.bind('delta9', [*a[:n], extra], [found_extra], **how)
                second, extra = found_second, found_extra
            vectors = found
        yield self.bind('generate', [self.pictures[(frame - 1) % 2], self.pictures[frame % 2], vectors, second, extra], [self.out[k]], time)

    # Pictures in and out

    def exchange(self):
        """Memory that both sides see: the new picture first, then the generated ones."""
        shape = 1 + self.generations, self.h, self.w, 4
        self.picture_bytes, total = self.w * self.h * 4, int(np.prod(shape))
        self.staging, memory = self.allocate('Buffer', vk.VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk.VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, size=total,
                                             usage=vk.VK_BUFFER_USAGE_TRANSFER_SRC_BIT | vk.VK_BUFFER_USAGE_TRANSFER_DST_BIT)
        self.host = np.frombuffer(vk.vkMapMemory(self.device, memory, 0, total, 0), np.uint8).reshape(shape)
        self.resources.callback(vk.vkUnmapMemory, self.device, memory)
        self.clock = self.make('QueryPool', queryType=vk.VK_QUERY_TYPE_TIMESTAMP, queryCount=2)

    def record(self, write):
        info = vk.VkCommandBufferAllocateInfo(commandPool=self.command_pool, level=vk.VK_COMMAND_BUFFER_LEVEL_PRIMARY, commandBufferCount=1)
        commands = vk.vkAllocateCommandBuffers(self.device, info)[0]
        vk.vkBeginCommandBuffer(commands, vk.VkCommandBufferBeginInfo())
        write(commands)
        vk.vkEndCommandBuffer(commands)
        return commands

    def frame(self, frame, generate):
        """The commands for a new picture; frame counts within the cycle."""
        def wait(commands, stage=vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, before=vk.VK_ACCESS_MEMORY_WRITE_BIT,
                 after=vk.VK_ACCESS_MEMORY_READ_BIT | vk.VK_ACCESS_MEMORY_WRITE_BIT):
            vk.vkCmdPipelineBarrier(commands, stage, stage, 0, 1, [vk.VkMemoryBarrier(srcAccessMask=before, dstAccessMask=after)], 0, None, 0, None)

        def region(i):
            return [vk.VkBufferImageCopy(bufferOffset=i * self.picture_bytes, imageExtent=vk.VkExtent3D(self.w, self.h, 1),
                                         imageSubresource=vk.VkImageSubresourceLayers(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1))]

        def write(commands):
            vk.vkCmdResetQueryPool(commands, self.clock, 0, 2)
            vk.vkCmdCopyBufferToImage(commands, self.staging, self.pictures[frame % 2].image, GENERAL, 1, region(0))
            wait(commands)
            vk.vkCmdWriteTimestamp(commands, vk.VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, self.clock, 0)
            steps = list(self.prepare(frame))
            if generate: steps += [[one] for k in range(self.generations) for one in self.between(frame, k)]
            for step in steps:
                for pipe, layout, place, groups in step:
                    vk.vkCmdBindPipeline(commands, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pipe)
                    vk.vkCmdBindDescriptorSets(commands, vk.VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, [place], 0, None)
                    vk.vkCmdDispatch(commands, *groups, 1)
                wait(commands, vk.VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, vk.VK_ACCESS_SHADER_WRITE_BIT, vk.VK_ACCESS_SHADER_READ_BIT | vk.VK_ACCESS_SHADER_WRITE_BIT)
            vk.vkCmdWriteTimestamp(commands, vk.VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, self.clock, 1)
            wait(commands)
            for k in range(self.generations if generate else 0):
                vk.vkCmdCopyImageToBuffer(commands, self.out[k].image, GENERAL, self.staging, 1, region(1 + k))
            wait(commands)
        return self.record(write)

    def reset(self, value=0.0):
        """Images as after a start. value: what the memory happens to hold; a program does not clear it."""
        def write(commands):
            stage, access = vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, vk.VK_ACCESS_MEMORY_READ_BIT | vk.VK_ACCESS_MEMORY_WRITE_BIT
            for x in self.images:
                fresh = vk.VkImageMemoryBarrier(oldLayout=vk.VK_IMAGE_LAYOUT_UNDEFINED, newLayout=GENERAL, dstAccessMask=access, image=x.image, subresourceRange=COLOR,
                                                srcQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED, dstQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED)
                vk.vkCmdPipelineBarrier(commands, stage, stage, 0, 0, None, 0, None, 1, [fresh])
                vk.vkCmdClearColorImage(commands, x.image, GENERAL, vk.VkClearColorValue(float32=[value] * 4), 1, [COLOR])
        commands = self.record(write)
        self.submit(commands)
        vk.vkFreeCommandBuffers(self.device, self.command_pool, 1, [commands])
        self.count, self.last = 0, None

    def feed(self, picture, generate=True):
        """One new picture; gives the pictures before it."""
        key = self.count % CYCLE, generate
        if key not in self.commands: self.commands[key] = self.frame(*key)
        self.host[0] = picture
        self.submit(self.commands[key])
        self.count += 1
        ticks = vk.ffi.new('uint64_t[2]')
        vk.vkGetQueryPoolResults(self.device, self.clock, 0, 2, 16, ticks, 8, vk.VK_QUERY_RESULT_64_BIT | vk.VK_QUERY_RESULT_WAIT_BIT)
        self.ms = (ticks[1] - ticks[0]) * self.period / 1e6
        return list(self.host[1:].copy()) if generate else []

    def run(self, a, b):
        if self.last is None or not np.array_equal(a, self.last): self.feed(a, False)
        out, self.last = self.feed(b), b.copy()
        return out if self.generations > 1 else out[0]
