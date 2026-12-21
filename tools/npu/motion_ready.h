#pragma once
#include <android/looper.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

// One-shot notification on the GPU coordinator's existing Android looper.
// The motion fence must be exportable as SYNC_FD. Successful export resets
// the fence payload. Keep this object and callback context alive until fired.
// All methods and the callback run on the same thread.
class MotionReady {
public:
    using Callback = void (*)(void*, bool);

    MotionReady() = default;
    MotionReady(const MotionReady&) = delete;
    MotionReady& operator=(const MotionReady&) = delete;
    ~MotionReady() {
        if (fd_ >= 0) {
            ALooper_removeFd(looper_, fd_);
            close(fd_);
        }
    }

    // After a failed arm, submit the GPU-only tail on the same queue.
    // Do not reuse an unexported fence until GPU completion and reset.
    bool arm(VkDevice device, VkFence motion, PFN_vkGetFenceFdKHR exportFd,
             Callback callback, void* context) {
        if (!exportFd || !callback || fd_ >= 0) return false;
        looper_ = ALooper_forThread();
        if (!looper_) return false;
        VkFenceGetFdInfoKHR info{};
        info.sType = VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR;
        info.fence = motion;
        info.handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
        int fd = -1;
        if (exportFd(device, &info, &fd) != VK_SUCCESS) return false;
        if (fd == -1) {
            callback(context, true);
            return true;
        }
        callback_ = callback;
        context_ = context;
        fd_ = fd;
        if (ALooper_addFd(looper_, fd, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
                          &MotionReady::ready, this) == 1) return true;
        close(fd_);
        fd_ = -1;
        return false;
    }

private:
    static int ready(int fd, int events, void* data) {
        auto& self = *static_cast<MotionReady*>(data);
        // Unregister before closing so a newly allocated fd cannot collide.
        ALooper_removeFd(self.looper_, fd);
        close(fd);
        self.fd_ = -1;
        const int errors = ALOOPER_EVENT_ERROR | ALOOPER_EVENT_HANGUP | ALOOPER_EVENT_INVALID;
        self.callback_(self.context_, (events & ALOOPER_EVENT_INPUT) && !(events & errors));
        return 1; // Already removed above.
    }

    int fd_ = -1;
    ALooper* looper_ = nullptr;
    Callback callback_ = nullptr;
    void* context_ = nullptr;
};
