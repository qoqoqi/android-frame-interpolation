// Own output buffers only. Nothing outside this process's pool is claimed here.
#pragma once
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <poll.h>
#include <unistd.h>

namespace npu_output {
// Invalid, interrupted, and timed out waits are NOT completion. Callers abandon the
// NPU process on failure; never publish the buffer or reuse its GPU command state.
inline bool ready(int fd, int ms) {
    if (fd == -1) return true;
    pollfd p{fd, POLLIN, 0};
    return fd >= 0 && poll(&p, 1, ms) == 1 && (p.revents & (POLLIN | POLLERR | POLLHUP | POLLNVAL)) == POLLIN;
}

class Lease {
    std::mutex m;
    std::condition_variable cv;
    bool outstanding = false;
    int fence = -1;
public:
    // Single serialized writer, asynchronous release callback.
    bool sent() {
        std::lock_guard<std::mutex> l(m);
        if (outstanding || fence != -1) return false;
        outstanding = true;
        return true;
    }
    void returned(int fd) {
        std::lock_guard<std::mutex> l(m);
        fence = fd;
        outstanding = false;
        cv.notify_all();
    }
    bool writable(int ms) {
        std::unique_lock<std::mutex> l(m);
        if (!cv.wait_for(l, std::chrono::milliseconds(ms), [&] { return !outstanding; })) return false;
        if (!ready(fence, ms)) return false;  // keep ownership if an unsignaled fence is retried
        if (fence >= 0) close(fence);
        fence = -1;
        return true;
    }
};
}  // namespace npu_output
