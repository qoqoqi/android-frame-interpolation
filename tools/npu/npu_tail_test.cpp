#include "npu_tail.h"
#ifdef NDEBUG
#error "Build this test with assertions enabled"
#endif
#include <cassert>
#include <sys/eventfd.h>

// Android-only. Stand in for an exportable Vulkan fence with an eventfd.
static int signalFd;
static VkResult VKAPI_CALL exportEvent(VkDevice, const VkFenceGetFdInfoKHR* info, int* fd) {
    assert(info->handleType == VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT);
    *fd = signalFd;
    return VK_SUCCESS;
}

int main() {
    ALooper_prepare(0);
    NpuWorker worker([](FrameRing::Ticket) { return NpuWorker::Status::Ok; });
    NpuDeadline policy(worker);
    int submitted = 0;
    auto gpuOnly = [](void* p, NpuDeadline::Optional selected) {
        assert(!selected);
        ++*static_cast<int*>(p);
    };
    NpuTail unsupported(policy, 1, gpuOnly, &submitted);
    assert(!unsupported.afterMotion({}, {}, nullptr));
    assert(submitted == 1);
    signalFd = -1;
    NpuTail signaled(policy, 2, gpuOnly, &submitted);
    assert(signaled.afterMotion({}, {}, exportEvent));
    assert(submitted == 2);

    for (int i = 0; i < 100; ++i) {
        signalFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        assert(signalFd >= 0);
        NpuTail pending(policy, i + 3, gpuOnly, &submitted);
        assert(pending.afterMotion({}, {}, exportEvent));
        assert(submitted == i + 2);
        assert(eventfd_write(signalFd, 1) == 0);
        for (int j = 0; j < 5 && submitted == i + 2; ++j)
            ALooper_pollOnce(100, nullptr, nullptr, nullptr);
        assert(submitted == i + 3);
    }
}
