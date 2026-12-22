#pragma once
#include "npu_worker.h"
#include <vulkan/vulkan.h>

// Submit the input commands first. Do not reset the fence or change either
// handle until the coordinator receives the matching completion. On a fence
// error, stop the experiment and quiesce the device before reusing memory.
struct NpuSlot {
    VkFence inputReady;
    void* input;
    void* output;
};

struct NpuDispatch {
    VkDevice device;
    std::array<NpuSlot, 3> slots;
    int (*executeShared)(void*, void*);

    NpuWorker::Status operator()(FrameRing::Ticket ticket) const noexcept {
        const auto& slot = slots[ticket.slot];
        const auto rc = vkWaitForFences(device, 1, &slot.inputReady, VK_TRUE, 10'000'000'000ULL);
        if (rc != VK_SUCCESS) return NpuWorker::Status::FenceFailed;
        if (executeShared(slot.input, slot.output) != 0) return NpuWorker::Status::InferenceFailed;
        return NpuWorker::Status::Ok;
    }
};
