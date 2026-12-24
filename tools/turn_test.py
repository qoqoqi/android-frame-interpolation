"""python tools/turn_test.py GLSLANG SPV_DIR: the picture drawn turned for the panel, turned back, is the picture drawn upright.

The last step of the engine with its own shaders on a desktop GPU: a real frame, an interpolated one, the frame rate window over it and
the shading rates. The three lines of live/live.cpp that place the frame rate window are repeated here (hud_steps)."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import vulkan as vk

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'motion'), str(ROOT / 'tools/npu')]
import mplan
import oracle_vk

# This binding lets go of what a structure points to once the structure was copied into a list, and the driver then reads freed
# memory. So every structure is kept until the end.
binding, kept = sys.modules['vulkan._vulkan'], []
make_struct = binding._new
binding._new = lambda ctype, **kw: kept.append(made := make_struct(ctype, **kw)) or made

SIZES = (1920, 1080), (1280, 960), (2880, 1800), (1284, 1082)
RGBA, FIELD, RATE = vk.VK_FORMAT_R8G8B8A8_UNORM, vk.VK_FORMAT_R16G16B16A16_SFLOAT, vk.VK_FORMAT_R8_UINT
GENERAL, ALL = vk.VK_IMAGE_LAYOUT_GENERAL, vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT
RW = vk.VK_ACCESS_MEMORY_READ_BIT | vk.VK_ACCESS_MEMORY_WRITE_BIT
STAGES = vk.VK_SHADER_STAGE_COMPUTE_BIT | vk.VK_SHADER_STAGE_FRAGMENT_BIT
RNG = vk.VkImageSubresourceRange(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1)
HUD = (100, 40, 150, 60)  # left, top, width, height


def back(im, turn):
    return np.rot90(im, turn)  # numpy turns to the left


def hud_steps(x, y, w, W, H, turn):
    px, py = W - 1 if turn >= 2 else 0, H - 1 if turn in (1, 2) else 0
    return (py - y) * w + px - x, (1, -w, -1, w)[turn], (w, 1, -w, -1)[turn], 0


class Draw(oracle_vk.Host):
    def __init__(self, directory, W, H):
        super().__init__(directory)
        self.load(mplan.Plan(W, H, [(0, W, H)] * 3, [mplan.Dispatch('luma', 8, 8, [0], 1, [W, H])]))  # only for the device
        self.W, self.H, self.side = W, H, (max(W, H) + 7) // 8
        dev = self.device
        host = vk.VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | vk.VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
        self.size = max(W * H * 8, 1 << 20)
        self.buf, mem = self.allocate('Buffer', host, size=self.size, usage=vk.VK_BUFFER_USAGE_TRANSFER_SRC_BIT | vk.VK_BUFFER_USAGE_TRANSFER_DST_BIT)
        self.map = np.frombuffer(vk.vkMapMemory(dev, mem, 0, self.size, 0), np.uint8)
        self.resources.callback(vk.vkUnmapMemory, dev, mem)
        self.hud, mem = self.allocate('Buffer', host, size=1 << 20, usage=vk.VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
        self.hudMap = np.frombuffer(vk.vkMapMemory(dev, mem, 0, 1 << 20, 0), np.uint8)
        self.resources.callback(vk.vkUnmapMemory, dev, mem)
        self.cp = self.make('CommandPool', queueFamilyIndex=0)
        sampled, storage, words = vk.VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, vk.VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
        bind = lambda i, t: vk.VkDescriptorSetLayoutBinding(binding=i, descriptorType=t, descriptorCount=1, stageFlags=STAGES)
        sets = [self.make('DescriptorSetLayout', pBindings=b) for b in ([bind(i, sampled) for i in range(4)] + [bind(4, storage)], [bind(0, words)])]
        self.layouts = [self.make('PipelineLayout', pSetLayouts=[s], pPushConstantRanges=[vk.VkPushConstantRange(stageFlags=STAGES, offset=0, size=128)]) for s in sets]
        pool = self.make('DescriptorPool', maxSets=2, pPoolSizes=[vk.VkDescriptorPoolSize(sampled, 4), vk.VkDescriptorPoolSize(storage, 1), vk.VkDescriptorPoolSize(words, 1)])
        self.sets = vk.vkAllocateDescriptorSets(dev, vk.VkDescriptorSetAllocateInfo(descriptorPool=pool, pSetLayouts=sets))
        edge = vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
        self.sampler = self.make('Sampler', minFilter=vk.VK_FILTER_LINEAR, magFilter=vk.VK_FILTER_LINEAR, addressModeU=edge, addressModeV=edge, addressModeW=edge)
        vk.vkUpdateDescriptorSets(dev, 1, [vk.VkWriteDescriptorSet(dstSet=self.sets[1], dstBinding=0, descriptorCount=1, descriptorType=words,
                                                                  pBufferInfo=[vk.VkDescriptorBufferInfo(self.hud, 0, 1 << 20)])], 0, None)
        use = vk.VK_IMAGE_USAGE_TRANSFER_SRC_BIT | vk.VK_IMAGE_USAGE_TRANSFER_DST_BIT
        self.rate = self.image(RATE, self.side, self.side, use | vk.VK_IMAGE_USAGE_STORAGE_BIT)
        self.target = [self.image(RGBA, w, h, use | vk.VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) for w, h in ((W, H), (H, W))]
        att = vk.VkAttachmentDescription(format=RGBA, samples=1, loadOp=vk.VK_ATTACHMENT_LOAD_OP_DONT_CARE, storeOp=vk.VK_ATTACHMENT_STORE_OP_STORE,
                                         stencilLoadOp=vk.VK_ATTACHMENT_LOAD_OP_DONT_CARE, stencilStoreOp=vk.VK_ATTACHMENT_STORE_OP_DONT_CARE, initialLayout=GENERAL, finalLayout=GENERAL)
        sub = vk.VkSubpassDescription(pipelineBindPoint=vk.VK_PIPELINE_BIND_POINT_GRAPHICS, pColorAttachments=[vk.VkAttachmentReference(0, GENERAL)])
        self.rp = self.make('RenderPass', pAttachments=[att], pSubpasses=[sub])
        self.fbs = [self.make('Framebuffer', renderPass=self.rp, pAttachments=[v], width=w, height=h, layers=1) for (_, v), (w, h) in zip(self.target, ((W, H), (H, W)))]
        self.pipes = {}

    def image(self, fmt, w, h, usage):
        im, _ = self.allocate('Image', vk.VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, imageType=vk.VK_IMAGE_TYPE_2D, format=fmt, extent=vk.VkExtent3D(w, h, 1), mipLevels=1,
                              arrayLayers=1, samples=1, usage=usage)
        view = self.make('ImageView', image=im, viewType=vk.VK_IMAGE_VIEW_TYPE_2D, format=fmt, subresourceRange=RNG)
        b = vk.VkImageMemoryBarrier(oldLayout=vk.VK_IMAGE_LAYOUT_UNDEFINED, newLayout=GENERAL, dstAccessMask=RW, srcQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED,
                                    dstQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED, image=im, subresourceRange=RNG)
        self.once(lambda cb: vk.vkCmdPipelineBarrier(cb, ALL, ALL, 0, 0, None, 0, None, 1, [b]))
        return im, view

    def once(self, record):
        cb = vk.vkAllocateCommandBuffers(self.device, vk.VkCommandBufferAllocateInfo(commandPool=self.cp, level=vk.VK_COMMAND_BUFFER_LEVEL_PRIMARY, commandBufferCount=1))[0]
        vk.vkBeginCommandBuffer(cb, vk.VkCommandBufferBeginInfo())
        record(cb)
        vk.vkCmdPipelineBarrier(cb, ALL, ALL, 0, 1, [vk.VkMemoryBarrier(srcAccessMask=RW, dstAccessMask=RW)], 0, None, 0, None)
        vk.vkEndCommandBuffer(cb)
        self.submit(cb)

    def region(self, w, h):
        return [vk.VkBufferImageCopy(imageSubresource=vk.VkImageSubresourceLayers(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1), imageExtent=vk.VkExtent3D(w, h, 1))]

    def inputs(self, frames, field, cut):
        for i, a in enumerate((*frames, field, cut)):
            h, w = a.shape[:2]
            im, view = self.image(RGBA if a.dtype == np.uint8 else FIELD, w, h, vk.VK_IMAGE_USAGE_TRANSFER_DST_BIT | vk.VK_IMAGE_USAGE_SAMPLED_BIT)
            self.map[:a.nbytes] = np.frombuffer(a.tobytes(), np.uint8)
            self.once(lambda cb: vk.vkCmdCopyBufferToImage(cb, self.buf, im, GENERAL, 1, self.region(w, h)))
            self.bind(i, view, vk.VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
        self.bind(4, self.rate[1], vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE)

    def bind(self, i, view, kind):
        info = vk.VkDescriptorImageInfo(sampler=self.sampler, imageView=view, imageLayout=GENERAL)
        vk.vkUpdateDescriptorSets(self.device, 1, [vk.VkWriteDescriptorSet(dstSet=self.sets[0], dstBinding=i, descriptorCount=1, descriptorType=kind, pImageInfo=[info])], 0, None)

    def stage(self, bit, name):
        raw = (self.directory / name).read_bytes()
        return vk.VkPipelineShaderStageCreateInfo(stage=bit, module=self.make('ShaderModule', codeSize=len(raw), pCode=raw), pName='main')

    def drawing(self, name, layout, blend):
        if name in self.pipes: return self.pipes[name]
        one, rest = vk.VK_BLEND_FACTOR_ONE, vk.VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
        mix = vk.VkPipelineColorBlendAttachmentState(blendEnable=blend, srcColorBlendFactor=one, dstColorBlendFactor=rest, srcAlphaBlendFactor=vk.VK_BLEND_FACTOR_ZERO,
                                                     dstAlphaBlendFactor=one, colorWriteMask=15)
        stages = [self.stage(vk.VK_SHADER_STAGE_VERTEX_BIT, 'window.spv'), self.stage(vk.VK_SHADER_STAGE_FRAGMENT_BIT, name)]
        vertex = vk.VkPipelineVertexInputStateCreateInfo()
        assembly = vk.VkPipelineInputAssemblyStateCreateInfo(topology=vk.VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        view = vk.VkPipelineViewportStateCreateInfo(viewportCount=1, scissorCount=1)
        raster = vk.VkPipelineRasterizationStateCreateInfo(lineWidth=1.0)
        samples = vk.VkPipelineMultisampleStateCreateInfo(rasterizationSamples=1)
        mixes, moving = [mix], [vk.VK_DYNAMIC_STATE_VIEWPORT, vk.VK_DYNAMIC_STATE_SCISSOR]
        blending, dynamic = vk.VkPipelineColorBlendStateCreateInfo(pAttachments=mixes), vk.VkPipelineDynamicStateCreateInfo(pDynamicStates=moving)
        ci = vk.VkGraphicsPipelineCreateInfo(pStages=stages, pVertexInputState=vertex, pInputAssemblyState=assembly, pViewportState=view, pRasterizationState=raster,
                                             pMultisampleState=samples, pColorBlendState=blending, pDynamicState=dynamic, layout=layout, renderPass=self.rp)
        p = self.pipes[name] = vk.vkCreateGraphicsPipelines(self.device, vk.VK_NULL_HANDLE, 1, [ci], None)[0]
        self.resources.callback(vk.vkDestroyPipeline, self.device, p, None)
        return p

    def picture(self, name, pc, turn, hud=False):
        W, H, odd = self.W, self.H, turn & 1
        w, h = (H, W) if odd else (W, H)
        point = vk.VK_PIPELINE_BIND_POINT_GRAPHICS
        steps = struct.pack('<4i', *hud_steps(*HUD[:3], W, H, turn))
        x, y, a, b = HUD
        cut = {0: (x, y, a, b), 1: (H - y - b, x, b, a), 2: (W - x - a, H - y - b, a, b), 3: (y, W - x - a, b, a)}[turn]  # as Engine::turned()

        def record(cb):
            vk.vkCmdBeginRenderPass(cb, vk.VkRenderPassBeginInfo(renderPass=self.rp, framebuffer=self.fbs[odd], renderArea=vk.VkRect2D(vk.VkOffset2D(0, 0), vk.VkExtent2D(w, h))),
                                    vk.VK_SUBPASS_CONTENTS_INLINE)
            vk.vkCmdSetViewport(cb, 0, 1, [vk.VkViewport(0, 0, w, h, 0, 1)])
            for n, layout, s, data, box in (name, self.layouts[0], self.sets[0], pc, (0, 0, w, h)), ('hud.spv', self.layouts[1], self.sets[1], steps, cut):
                if n == 'hud.spv' and not hud: continue
                vk.vkCmdSetScissor(cb, 0, 1, [vk.VkRect2D(vk.VkOffset2D(*box[:2]), vk.VkExtent2D(*box[2:]))])
                vk.vkCmdBindPipeline(cb, point, self.drawing(n, layout, n == 'hud.spv'))
                vk.vkCmdBindDescriptorSets(cb, point, layout, 0, 1, [s], 0, None)
                vk.vkCmdPushConstants(cb, layout, STAGES, 0, len(data), vk.ffi.new('char[]', data))
                vk.vkCmdDraw(cb, 3, 1, 0, turn if n != 'hud.spv' else 0)
            vk.vkCmdEndRenderPass(cb)

        self.once(record)
        self.once(lambda cb: vk.vkCmdCopyImageToBuffer(cb, self.target[odd][0], GENERAL, self.buf, 1, self.region(w, h)))
        return back(self.map[:w * h * 4].reshape(h, w, 4).copy(), turn)

    def rates(self, pc, turn):
        w, h = ((self.H, self.W) if turn & 1 else (self.W, self.H))
        w, h = (w + 7) // 8, (h + 7) // 8
        if 'rate' not in self.pipes:
            ci = vk.VkComputePipelineCreateInfo(stage=self.stage(vk.VK_SHADER_STAGE_COMPUTE_BIT, 'rate.spv'), layout=self.layouts[0])
            self.pipes['rate'] = vk.vkCreateComputePipelines(self.device, vk.VK_NULL_HANDLE, 1, [ci], None)[0]
            self.resources.callback(vk.vkDestroyPipeline, self.device, self.pipes['rate'], None)

        def record(cb):
            vk.vkCmdBindPipeline(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, self.pipes['rate'])
            vk.vkCmdBindDescriptorSets(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, self.layouts[0], 0, 1, [self.sets[0]], 0, None)
            vk.vkCmdPushConstants(cb, self.layouts[0], STAGES, 0, 128, vk.ffi.new('char[]', pc))
            vk.vkCmdDispatch(cb, (w + 7) // 8, (h + 7) // 8, 1)

        self.once(record)
        self.once(lambda cb: vk.vkCmdCopyImageToBuffer(cb, self.rate[0], GENERAL, self.buf, 1, self.region(w, h)))
        r = back(self.map[:w * h].reshape(h, w).copy(), turn)
        return np.choose(np.searchsorted([0, 1, 4, 5], r), [0, 4, 1, 5]) if turn & 1 else r  # wide in the window is tall in the picture


def scene(W, H, seed=5):
    """Two frames: flat, ribbed one way, ribbed the other, noise; the lot moves by (6, 2)."""
    rng = np.random.default_rng(seed)
    big = np.full((H + 8, W + 8, 3), 90.0)
    y, x = np.mgrid[:H + 8, :W + 8]
    big += (x * 60 / W + y * 40 / H)[..., None]
    third = W // 3
    big[:H // 2, third:2 * third] += (40 * (x % 2))[:H // 2, third:2 * third, None]
    big[H // 2:, third:2 * third] += (40 * (y % 2))[H // 2:, third:2 * third, None]
    big[:, 2 * third:] += rng.integers(-40, 40, big[:, 2 * third:].shape)
    big = np.clip(big, 0, 255).astype(np.uint8)
    cut = lambda dx, dy: np.dstack([big[dy:dy + H, dx:dx + W], np.full((H, W), 255, np.uint8)])
    return cut(6, 2), cut(0, 0)


def main():
    if len(sys.argv) < 4:
        # Each size in a process of its own: Mesa's lavapipe now and then crashes in the fourth device of one process.
        sys.exit(max(abs(subprocess.run([sys.executable, *sys.argv, f'{w}x{h}']).returncode) for w, h in SIZES))
    glslang, spv = sys.argv[1], Path(sys.argv[2])
    failed = 0
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        for f, t in ('engine/window.vert', 'window'), ('engine/show.frag', 'show'), ('engine/rate.comp', 'rate'), ('live/hud.frag', 'hud'):
            subprocess.run([glslang, '-V', '--target-env', 'vulkan1.1', '-Os', '-o', str(td / f'{t}.spv'), str(ROOT / f)], check=True, stdout=subprocess.DEVNULL)
        for k in 'synth_frag', 'mid_frag', 'luma': (td / f'{k}.spv').write_bytes((spv / f'{k}.spv').read_bytes())
        for W, H in [tuple(map(int, sys.argv[3].split('x')))]:
            d = Draw(td, W, H)
            x, y, w, h = HUD
            rng = np.random.default_rng(1)
            alpha = rng.integers(0, 256, (h, w, 1))
            d.hudMap[:w * h * 4] = np.concatenate([rng.integers(0, 256, (h, w, 3)) * alpha // 255, alpha], 2).astype(np.uint8).ravel()
            for name, plan in ('synth_frag.spv', mplan.build(W, H)), ('mid_frag.spv', mplan.fine(W, H)):
                op = [o for o in plan.ops if isinstance(o, mplan.Dispatch)]
                op = next(o for o in reversed(op) if o.kernel == name[:-9])
                _, gw, gh = plan.images[op.tex[2]]
                field = np.zeros((gh, gw, 4), np.float16)
                field[..., 0], field[..., 1] = 6 / W / op.f[2], 2 / H / op.f[3]  # uv, as the shader scales it
                _, ow, oh = plan.images[op.tex[3]]
                d.inputs(scene(W, H), field, np.zeros((oh, ow, 4), np.float16))
                pc = lambda t: struct.pack('<16i16f', *op.i, *([0] * (12 - len(op.i))), t, 0, 0, 0, *op.f, *([0.] * (16 - len(op.f))))
                for shader in (name, 'show.spv'):
                    want = d.picture(shader, pc(0), 0, True)
                    assert want[..., :3].std() > 5, 'an empty picture proves nothing'
                    bare = d.picture(shader, pc(0), 0)
                    touched = np.argwhere((want != bare).any(2))
                    assert touched.min(0).tolist() >= [y, x] and (touched.max(0) < [y + h, x + w]).all() and len(touched) > w * h * .8
                    for t in 1, 2, 3:
                        diff = np.abs(d.picture(shader, pc(t), t, True).astype(int) - want)
                        ok = diff.max() <= 2 and (diff > 1).mean() < 1e-4
                        failed += not ok
                        print(f'{W}x{H} {shader[:-4]:10} {t * 90:3}  largest difference {diff.max()}, pixels not equal {100 * (diff.max(2) > 0).mean():.3f} %  {"ok" if ok else "FAILED"}')
                if name.startswith('synth'):
                    want = d.rates(pc(0), 0)
                    for t in 1, 2, 3:
                        got = d.rates(pc(t), t)
                        n = min(want.shape[0], got.shape[0]), min(want.shape[1], got.shape[1])
                        same = (want[:n[0], :n[1]] == got[:n[0], :n[1]]).mean()
                        share = [round(float((r == v).mean()) * 100) for r in (want, got) for v in (0, 1, 4, 5)]
                        ok = same > .9 and min(share[1:4]) > 5
                        failed += not ok
                        print(f'{W}x{H} rates      {t * 90:3}  same tiles {100 * same:.1f} %, 1x1 1x2 2x1 2x2 {share[:4]} -> {share[4:]} %  {"ok" if ok else "FAILED"}')
            d.close()
    sys.exit(f'{failed} failed' if failed else 0)


if __name__ == '__main__':
    main()
