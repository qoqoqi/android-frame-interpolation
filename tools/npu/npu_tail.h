#pragma once
#include "motion_ready.h"
#include "npu_deadline.h"

// The coordinator submits preprocessing and motion first, then returns to
// its looper. SubmitTail queues synthesis, using no NPU resources on a miss.
// Keep the frame and all of its command buffers alive until GPU retirement.
class NpuTail {
public:
    using SubmitTail = void (*)(void*, NpuDeadline::Optional);

    NpuTail(NpuDeadline& policy, uint64_t frame, SubmitTail submit, void* context)
        : policy_(policy), frame_(frame), submit_(submit), context_(context) {}

    // One call per frame. False means GPU-only was submitted immediately
    // and the caller must recover the export fence after GPU retirement.
    bool afterMotion(VkDevice device, VkFence motion, PFN_vkGetFenceFdKHR exportFd) {
        if (watch_.arm(device, motion, exportFd, onMotion, this)) return true;
        onMotion(this, false);
        return false;
    }

private:
    static void onMotion(void* data, bool ready) {
        auto& self = *static_cast<NpuTail*>(data);
        auto selected = ready ? self.policy_.select(self.frame_) : std::nullopt;
        self.submit_(self.context_, selected);
    }

    NpuDeadline& policy_;
    uint64_t frame_;
    SubmitTail submit_;
    void* context_;
    MotionReady watch_;
};
