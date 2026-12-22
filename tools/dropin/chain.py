"""Desktop runner for a drop-in file: reads it by the rules of Eden's lossless_dll.cpp and runs the passes with the images, bindings,
samplers, barriers and group counts of its lsfg_*.cpp (both GPL-3.0-or-later, https://git.eden-emu.dev/eden-emu/eden).

READ_AS=eden (default), rf or gamenative picks the set of shaders and how a program numbers their bindings. For gamenative
DXBC_TRANSLATOR has to be a command that turns each given X.dxbc into X.spv as that program does, and GAMENATIVE_MIPMAPS may
name the SPIR-V that it uses for slot 255 instead of ours. QUALITY=1 runs the graph of the quality setting."""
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

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'npu'))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'motion'))
import oracle_vk
from slots import OFFSET, OFFSET_DXBC, OFFSET_RF, QUALITY, SLOTS

READ_AS = {'eden': OFFSET, 'rf': OFFSET_RF, 'gamenative': OFFSET_DXBC}


def read(data):
    """RT_RCDATA resources by number; raises where the emulator would refuse the file."""
    u16, u32 = (lambda at: struct.unpack_from('<H', data, at)[0]), (lambda at: struct.unpack_from('<I', data, at)[0])
    assert u16(0) == 0x5A4D, 'not a Windows file'
    pe = u32(0x3C)
    assert u32(pe) == 0x4550, 'not a PE file'
    optional = pe + 24
    directory = optional + {0x10B: 96, 0x20B: 112}[u16(optional)]
    table = optional + u16(pe + 20)
    sections = [(u32(s + 12), u32(s + 8), u32(s + 20), u32(s + 16)) for s in range(table, table + 40 * u16(pe + 6), 40)]

    def offset(rva):
        for va, size, raw, raw_size in sections:
            if va <= rva < va + max(size, raw_size):
                return rva - va + raw
        raise AssertionError('address outside the file')

    def entries(at):
        n = u16(at + 12) + u16(at + 14)
        return [(u32(at + 16 + 8 * i), u32(at + 20 + 8 * i)) for i in range(n)]

    root, out = offset(u32(directory + 16)), {}
    for kind, a in entries(root):
        if kind != 10: continue
        for name, b in entries(root + (a & 0x7fffffff)):
            for _, c in entries(root + (b & 0x7fffffff))[:1]:
                at, size = offset(u32(root + c)), u32(root + c + 4)
                assert at + size <= len(data)
                out[name] = data[at:at + size]
    return out


@lru_cache(None)
def translate(codes):
    """DXBC to SPIR-V."""
    with tempfile.TemporaryDirectory() as td:
        files = [Path(td) / f'{i}.dxbc' for i in range(len(codes))]
        for f, c in zip(files, codes): f.write_bytes(c)
        subprocess.run([*shlex.split(os.environ['DXBC_TRANSLATOR']), *map(str, files)], check=True)
        return [f.with_suffix('.spv').read_bytes() for f in files]


def shaders(data, offset=OFFSET, slots=SLOTS):
    found = read(data)
    codes = [found[id + offset] for id in slots]
    if codes[0][:4] == b'DXBC': codes = translate(tuple(codes))
    out = {}
    for code, (name, kinds) in zip(codes, slots.values()):
        if name == 'mipmaps' and offset == OFFSET_DXBC and 'GAMENATIVE_MIPMAPS' in os.environ:  # taken as it is
            out[name] = Path(os.environ['GAMENATIVE_MIPMAPS']).read_bytes()
            continue
        assert len(code) % 4 == 0 and code[:4] == b'\x03\x02\x23\x07', f'{name}: no SPIR-V'
        out[name] = renumber(code, name, kinds, offset == OFFSET)
    return out


def renumber(code, name, kinds, in_order=True):
    """As the programs do: the bindings get the numbers 0, 1, 2 in the order of their set and number (Eden) or as they come (lsfg-vk)."""
    w, at, places, sets = list(struct.unpack(f'<{len(code) // 4}I', code)), 5, [], {}
    while at < len(w):
        n, op = w[at] >> 16, w[at] & 0xffff
        if op == 54: break
        if op == 71 and w[at + 2] == 34: sets[w[at + 1]] = w[at + 3]
        if op == 71 and w[at + 2] == 33: places.append((w[at + 1], w[at + 3], at + 3))
        at += n
    assert len(places) == len(kinds), f'{name}: {len(places)} bindings, {len(kinds)} expected'
    for i, (_, _, at) in enumerate(sorted(places, key=lambda p: (sets.get(p[0], 0), p[1])) if in_order else places): w[at] = i
    return struct.pack(f'<{len(w)}I', *w)


class Chain(oracle_vk.Host):
    """run(a, b) gives the generated pictures between a and b. Consecutive calls share a frame, as in a game."""
    def __init__(self, data, w=1920, h=1080, flow=1.0, generations=1, offset=None, quality=None):
        if offset is None: offset = READ_AS[os.environ.get('READ_AS', 'eden')]
        if quality is None: quality = 'QUALITY' in os.environ
        slots, self.m = (QUALITY, 2) if quality else (SLOTS, 1)
        self.kinds = dict(slots.values())
        self.resources, self.code = ExitStack(), shaders(data, offset, slots)
        self.w, self.h, self.flow, self.generations = w, h, flow, generations
        self.count, self.last = 0, None
        self.device_()
        self.build()
        self.reset()

    def device_(self):
        app = vk.VkApplicationInfo(apiVersion=vk.VK_MAKE_VERSION(1, 3, 0))
        self.instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(pApplicationInfo=app), None)
        self.resources.callback(vk.vkDestroyInstance, self.instance, None)
        pd = max(vk.vkEnumeratePhysicalDevices(self.instance), key=lambda p: vk.vkGetPhysicalDeviceProperties(p).deviceType == vk.VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        properties = vk.vkGetPhysicalDeviceProperties(pd)
        self.name, self.period = properties.deviceName, properties.limits.timestampPeriod
        self.props = vk.vkGetPhysicalDeviceMemoryProperties(pd)
        family = next(i for i, q in enumerate(vk.vkGetPhysicalDeviceQueueFamilyProperties(pd)) if q.queueFlags & vk.VK_QUEUE_COMPUTE_BIT)
        null = vk.VkPhysicalDeviceRobustness2FeaturesEXT(nullDescriptor=True)
        half = vk.VkPhysicalDeviceShaderFloat16Int8Features(pNext=null, shaderFloat16=True)
        more = vk.VkPhysicalDeviceVulkanMemoryModelFeatures(pNext=half, vulkanMemoryModel=True)
        features = vk.VkPhysicalDeviceFeatures(shaderStorageImageWriteWithoutFormat=True)
        self.device = vk.vkCreateDevice(pd, vk.VkDeviceCreateInfo(
            pNext=more, pQueueCreateInfos=[vk.VkDeviceQueueCreateInfo(queueFamilyIndex=family, queueCount=1, pQueuePriorities=[1.0])],
            ppEnabledExtensionNames=['VK_EXT_robustness2', 'VK_KHR_shader_float16_int8', 'VK_KHR_vulkan_memory_model', 'VK_KHR_shader_float_controls'], pEnabledFeatures=[features]), None)
        self.resources.callback(vk.vkDestroyDevice, self.device, None)
        self.queue = vk.vkGetDeviceQueue(self.device, family, 0)
        self.commands = self.make('CommandPool', queueFamilyIndex=family, flags=vk.VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT)

    def image(self, w, h, fmt=vk.VK_FORMAT_R8G8B8A8_UNORM):
        w, h = max(1, w), max(1, h)
        usage = (vk.VK_IMAGE_USAGE_TRANSFER_SRC_BIT | vk.VK_IMAGE_USAGE_TRANSFER_DST_BIT | vk.VK_IMAGE_USAGE_STORAGE_BIT | vk.VK_IMAGE_USAGE_SAMPLED_BIT)
        im, _ = self.allocate('Image', vk.VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, imageType=vk.VK_IMAGE_TYPE_2D, format=fmt, extent=vk.VkExtent3D(w, h, 1),
                              mipLevels=1, arrayLayers=1, samples=vk.VK_SAMPLE_COUNT_1_BIT, usage=usage)
        rng = vk.VkImageSubresourceRange(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1)
        view = self.make('ImageView', image=im, viewType=vk.VK_IMAGE_VIEW_TYPE_2D, format=fmt, subresourceRange=rng)
        self.images.append((im, rng))
        return view, w, h, im

    def sampler(self, edge=False, white=False):
        mode = vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE if edge else vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER
        return self.make('Sampler', minFilter=vk.VK_FILTER_LINEAR, magFilter=vk.VK_FILTER_LINEAR, addressModeU=mode, addressModeV=mode, addressModeW=mode,
                         borderColor=vk.VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE if white else vk.VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK)

    def settings(self, t=0.0, first=0, first_s=0):
        buf, mem = self.allocate('Buffer', vk.VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk.VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, size=48,
                                 usage=vk.VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)
        p = vk.vkMapMemory(self.device, mem, 0, 48, 0)
        p[:48] = struct.pack('<6I3f3I', 0, 0, first, first_s, 0, 0, 1 / self.flow, t, 0.5, 0, 0, 0)
        vk.vkUnmapMemory(self.device, mem)
        return buf

    def bind(self, name, *items):
        """A descriptor set: buffers, samplers and image views in the order of the slot. None is an input that is not there."""
        kinds = self.kinds[name]
        assert len(kinds) == len(items), (name, len(kinds), len(items))
        if name not in self.pipes:
            types = [dict(U=vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, S=vk.VK_DESCRIPTOR_TYPE_SAMPLER, I=vk.VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                          O=vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE)[k[0]] for k in kinds]
            cs = vk.VK_SHADER_STAGE_COMPUTE_BIT
            dsl = self.make('DescriptorSetLayout', pBindings=[vk.VkDescriptorSetLayoutBinding(binding=i, descriptorType=t, descriptorCount=1, stageFlags=cs) for i, t in enumerate(types)])
            layout = self.make('PipelineLayout', pSetLayouts=[dsl])
            mod = self.make('ShaderModule', codeSize=len(self.code[name]), pCode=self.code[name])
            stage = vk.VkPipelineShaderStageCreateInfo(stage=cs, module=mod, pName='main')  # the names keep the memory alive
            info = vk.VkComputePipelineCreateInfo(stage=stage, layout=layout)
            pipe = vk.vkCreateComputePipelines(self.device, vk.VK_NULL_HANDLE, 1, [info], None)[0]
            self.resources.callback(vk.vkDestroyPipeline, self.device, pipe, None)
            self.pipes[name] = types, dsl, layout, pipe
        types, dsl, layout, pipe = self.pipes[name]
        ds = vk.vkAllocateDescriptorSets(self.device, vk.VkDescriptorSetAllocateInfo(descriptorPool=self.pool, pSetLayouts=[dsl]))[0]
        for i, (t, x) in enumerate(zip(types, items)):
            if t == vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
                info = vk.VkDescriptorBufferInfo(buffer=x, offset=0, range=48)
            elif t == vk.VK_DESCRIPTOR_TYPE_SAMPLER:
                info = vk.VkDescriptorImageInfo(sampler=x)
            else:
                info = vk.VkDescriptorImageInfo(imageView=x[0] if x else vk.VK_NULL_HANDLE, imageLayout=vk.VK_IMAGE_LAYOUT_GENERAL)
            write = vk.VkWriteDescriptorSet(dstSet=ds, dstBinding=i, descriptorCount=1, descriptorType=t,
                                            **{'pBufferInfo' if t == vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER else 'pImageInfo': [info]})
            vk.vkUpdateDescriptorSets(self.device, 1, [write], 0, None)
        return name, layout, pipe, ds

    def build(self):
        self.images, self.pipes = [], {}
        kinds = (vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, vk.VK_DESCRIPTOR_TYPE_SAMPLER, vk.VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE)
        self.pool = self.make('DescriptorPool', maxSets=2048, pPoolSizes=[vk.VkDescriptorPoolSize(k, 8192) for k in kinds])
        plain, white, edge = self.sampler(), self.sampler(white=True), self.sampler(edge=True)
        half = lambda w, h: ((w + 1) >> 1, (h + 1) >> 1)
        self.frames = [self.image(self.w, self.h) for _ in range(2)]
        fw, fh = max(1, int(self.w * self.flow)), max(1, int(self.h * self.flow))
        mips = [self.image(fw >> i, fh >> i, vk.VK_FORMAT_R8_UNORM) for i in range(7)]
        self.shared = {}
        zero, group = self.settings(), lambda im, s: ((im[1] + (1 << s) - 1) >> s, (im[2] + (1 << s) - 1) >> s)
        first = [[(self.bind('mipmaps', zero, plain, f, *mips), group((0, fw, fh), 6))] for f in self.frames]
        alpha, stages = [], [[], [], []]
        last = [[], [], []]
        m = self.m
        for mip in mips:
            h1 = half(mip[1], mip[2]); q = half(*h1)
            t1, t2, t3 = [self.image(*h1) for _ in range(m)], [self.image(*h1) for _ in range(m)], [self.image(*q) for _ in range(2 * m)]
            outs = [[self.image(*q) for _ in range(2 * m)] for _ in range(3)]
            alpha.append(outs)
            stages[0].append((self.bind('alpha0', plain, mip, *t1), group(t1[0], 3)))
            stages[1].append((self.bind('alpha1', plain, *t1, *t2), group(t1[0], 3)))
            stages[2].append((self.bind('alpha2', plain, *t2, *t3), group(t3[0], 3)))
            for i in range(3): last[i].append((self.bind('alpha3', plain, *t3, *outs[i]), group(t3[0], 3)))
        a0 = alpha[0]
        q = a0[0][0][1:3]
        b1, b2 = [self.image(*q) for _ in range(2)], [self.image(*q) for _ in range(2)]
        beta = [self.image(q[0] >> i, q[1] >> i, vk.VK_FORMAT_R8_UNORM) for i in range(6)]
        bs = [(self.bind('beta0', white, *a0[(i + 1) % 3], *a0[(i + 2) % 3], *a0[i], *b1), group(b1[0], 3)) for i in range(3)]
        rest = [(self.bind('beta1', plain, *b1, *b2), group(b1[0], 3)), (self.bind('beta2', plain, *b2, *b1), group(b1[0], 3)),
                (self.bind('beta3', plain, *b1, *b2), group(b1[0], 3)), (self.bind('beta4', self.settings(.5), plain, *b2, *beta), group(b1[0], 5))]
        for n in range(6):  # by frame number: the pictures alternate between two images, the features between three
            self.shared[n] = [first[n % 2], *stages, last[n % 3], [bs[n % 3]], *([r] for r in rest)]
        self.out = [self.image(self.w, self.h) for _ in range(self.generations)]
        F = vk.VK_FORMAT_R16G16B16A16_SFLOAT
        gi, di = [], []
        for i in range(7):
            q = alpha[6 - i][0][0][1:3]
            gi.append(([self.image(*q) for _ in range(m + 2)], [self.image(*q) for _ in range(2 * m)], self.image(*q, F)))
            if i >= 4: di.append(([self.image(*q) for _ in range(m + 2)], [self.image(*q) for _ in range(2 * m)], self.image(*q, F), self.image(*q, F)))
        self.generated = {}
        for k in range(self.generations):
            t = (k + 1) / (self.generations + 1)
            normal = self.settings(t)
            per = [[] for _ in range(6)]
            for i in range(7):
                level, (t1, t2, o), prev = 6 - i, gi[i], gi[i - 1][2] if i else None
                s, g = self.settings(t, first=1) if i == 0 else normal, group(gi[i][0][0], 3)
                heads = [self.bind('match', s, white, edge, *alpha[level][(j + 2) % 3], *alpha[level][j], prev, *t1[:3]) for j in range(3)]
                tail = [self.bind('gamma1', plain, *t1[:3], *t2), self.bind('gamma2', plain, *t2, *t1[:2 * m]), self.bind('gamma3', plain, *t1[:2 * m], *t2),
                        self.bind('gamma4', s, plain, edge, *t2, prev, beta[min(level, 5)], o)]
                for n in range(6): per[n] += [[(x, g)] for x in (heads[n % 3], *tail)]
                if i < 4: continue
                t1, t2, o1, o2 = di[i - 4]
                pg, p1, p2 = (gi[i - 1][2], di[i - 5][2], di[i - 5][3]) if i > 4 else (None, None, None)
                s = self.settings(t, first_s=1) if i == 4 else normal
                heads = [self.bind('match', s, white, edge, *alpha[level][(j + 2) % 3], *alpha[level][j], pg, *t1[:3]) for j in range(3)]
                sixth = [self.bind('delta5', s, white, edge, *alpha[level][(j + 2) % 3], *alpha[level][j], pg, p1, *t2[:m]) for j in range(3)]
                a = [self.bind('delta1', plain, *t1[:3], *t2), self.bind('delta2', plain, *t2, *t1[:2 * m]), self.bind('delta3', plain, *t1[:2 * m], *t2),
                     self.bind('delta4', s, plain, edge, *t2, pg, beta[level], o1)]
                b = [self.bind('delta6', plain, *t2[:m], *t1[:m]), self.bind('delta7', plain, *t1[:m], *t2[:m]), self.bind('delta8', plain, *t2[:m], *t1[:m]),
                     self.bind('delta9', s, plain, edge, *t1[:m], p2, o2)]
                for n in range(6): per[n] += [[(x, g)] for x in (heads[n % 3], *a, sixth[n % 3], *b)]
            final = [self.bind('generate', normal, plain, edge, self.frames[1 - j], self.frames[j], gi[6][2], di[2][2], di[2][3], self.out[k]) for j in range(2)]
            for n in range(6):
                per[n].append([(final[n % 2], group((0, self.w, self.h), 4))])
                self.generated[n, k] = per[n]
        self.fields = dict(gamma=gi, delta=di, alpha=alpha, mips=mips)
        self.nbytes = self.w * self.h * 4
        host = vk.VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk.VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
        n = 1 + self.generations
        self.staging, mem = self.allocate('Buffer', host, size=n * self.nbytes, usage=vk.VK_BUFFER_USAGE_TRANSFER_SRC_BIT | vk.VK_BUFFER_USAGE_TRANSFER_DST_BIT)
        self.host = np.frombuffer(vk.vkMapMemory(self.device, mem, 0, n * self.nbytes, 0), np.uint8).reshape(n, self.h, self.w, 4)
        self.resources.callback(vk.vkUnmapMemory, self.device, mem)
        self.queries = self.make('QueryPool', queryType=vk.VK_QUERY_TYPE_TIMESTAMP, queryCount=2)
        self.cmds = {}

    def command(self, key):
        """Recorded once per place in the six frame cycle. key: (frame number % 6, generate or not)"""
        if key in self.cmds: return self.cmds[key]
        n, generate = key
        cb = vk.vkAllocateCommandBuffers(self.device, vk.VkCommandBufferAllocateInfo(commandPool=self.commands, level=vk.VK_COMMAND_BUFFER_LEVEL_PRIMARY, commandBufferCount=1))[0]
        general, compute, everything = vk.VK_IMAGE_LAYOUT_GENERAL, vk.VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT
        rw = vk.VK_ACCESS_MEMORY_READ_BIT | vk.VK_ACCESS_MEMORY_WRITE_BIT

        def barrier(stage=everything, access=rw):
            vk.vkCmdPipelineBarrier(cb, stage, stage, 0, 1, [vk.VkMemoryBarrier(srcAccessMask=access, dstAccessMask=access)], 0, None, 0, None)

        def copy(i):
            return [vk.VkBufferImageCopy(bufferOffset=i * self.nbytes, imageSubresource=vk.VkImageSubresourceLayers(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1),
                                         imageExtent=vk.VkExtent3D(self.w, self.h, 1))]

        def passes(steps):
            for step in steps:
                barrier(compute, vk.VK_ACCESS_SHADER_READ_BIT | vk.VK_ACCESS_SHADER_WRITE_BIT)
                for (_, layout, pipe, ds), (gx, gy) in step:
                    vk.vkCmdBindPipeline(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pipe)
                    vk.vkCmdBindDescriptorSets(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, [ds], 0, None)
                    vk.vkCmdDispatch(cb, gx, gy, 1)

        vk.vkBeginCommandBuffer(cb, vk.VkCommandBufferBeginInfo())
        vk.vkCmdResetQueryPool(cb, self.queries, 0, 2)
        vk.vkCmdCopyBufferToImage(cb, self.staging, self.frames[n % 2][3], general, 1, copy(0))
        barrier()
        vk.vkCmdWriteTimestamp(cb, vk.VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, self.queries, 0)
        passes(self.shared[n])
        if generate:
            for k in range(self.generations): passes(self.generated[n, k])
        vk.vkCmdWriteTimestamp(cb, vk.VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, self.queries, 1)
        barrier()
        if generate:
            for k in range(self.generations): vk.vkCmdCopyImageToBuffer(cb, self.out[k][3], general, self.staging, 1, copy(k + 1))
        barrier()
        vk.vkEndCommandBuffer(cb)
        self.cmds[key] = cb
        return cb

    def reset(self, value=0.0):
        """Images as after a start. value: what the memory happens to hold; a program does not clear it."""
        self.count, self.last = 0, None
        cb = vk.vkAllocateCommandBuffers(self.device, vk.VkCommandBufferAllocateInfo(commandPool=self.commands, level=vk.VK_COMMAND_BUFFER_LEVEL_PRIMARY, commandBufferCount=1))[0]
        everything, rw = vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, vk.VK_ACCESS_MEMORY_READ_BIT | vk.VK_ACCESS_MEMORY_WRITE_BIT
        vk.vkBeginCommandBuffer(cb, vk.VkCommandBufferBeginInfo())
        for im, rng in self.images:
            vk.vkCmdPipelineBarrier(cb, everything, everything, 0, 0, None, 0, None, 1, [vk.VkImageMemoryBarrier(
                oldLayout=vk.VK_IMAGE_LAYOUT_UNDEFINED, newLayout=vk.VK_IMAGE_LAYOUT_GENERAL, dstAccessMask=rw, srcQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED,
                dstQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED, image=im, subresourceRange=rng)])
            vk.vkCmdClearColorImage(cb, im, vk.VK_IMAGE_LAYOUT_GENERAL, vk.VkClearColorValue(float32=[value] * 4), 1, [rng])
        vk.vkEndCommandBuffer(cb)
        self.submit(cb)
        vk.vkFreeCommandBuffers(self.device, self.commands, 1, [cb])

    def feed(self, picture, generate=True):
        self.host[0] = picture
        self.submit(self.command((self.count % 6, generate)))
        self.count += 1
        t = np.frombuffer(vk.ffi.buffer(self.results()), np.uint64)
        self.ms = float(t[1] - t[0]) * self.period * 1e-6
        return [self.host[k + 1].copy() for k in range(self.generations)] if generate else []

    def results(self):
        data = vk.ffi.new('uint64_t[2]')
        vk.vkGetQueryPoolResults(self.device, self.queries, 0, 2, 16, data, 8, vk.VK_QUERY_RESULT_64_BIT | vk.VK_QUERY_RESULT_WAIT_BIT)
        return data

    def run(self, a, b):
        if self.last is None or not np.array_equal(self.last, a): self.feed(a, False)
        out = self.feed(b)
        self.last = b.copy()
        return out[0] if self.generations == 1 else out
