#pragma once
#include "npu_tail.h"

// Same queue as motion. gpuOnly must not bind/read any shared NPU buffer.
// Each assisted command buffer reads only the corresponding output slot.
// The coordinator keeps this object alive until submission and checks result
// before relying on the final fence. A submission error needs device recovery.
struct GpuSynthesis {
    VkQueue queue;
    VkFence finished;
    VkCommandBuffer gpuOnly;
    std::array<VkCommandBuffer, 3> assisted;
    NpuDeadline::Optional selected{};
    VkResult result = VK_NOT_READY;

    static void submit(void* context, NpuDeadline::Optional ticket) {
        auto& frame = *static_cast<GpuSynthesis*>(context);
        frame.selected = ticket;
        const auto command = ticket ? frame.assisted[ticket->slot] : frame.gpuOnly;
        VkSubmitInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        info.commandBufferCount = 1;
        info.pCommandBuffers = &command;
        frame.result = vkQueueSubmit(frame.queue, 1, &info, frame.finished);
    }
};
