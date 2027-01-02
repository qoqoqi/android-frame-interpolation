#include "lease.hpp"
#include <cassert>
#include <sys/eventfd.h>
#include <thread>

int main() {
    npu_output::Lease p;
    assert(p.writable(0));
    assert(p.sent());
    assert(!p.sent() && !p.writable(0));  // replacement callback not delivered
    int signal = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    assert(signal >= 0);
    p.returned(dup(signal));
    assert(!p.writable(1));  // callback arrived; previous buffer is still in use
    assert(eventfd_write(signal, 1) == 0 && p.writable(10));
    close(signal);
    assert(p.sent());
    std::thread callback([&] { p.returned(-1); });
    assert(p.writable(1000));
    callback.join();
    int broken[2];
    assert(pipe(broken) == 0);
    close(broken[1]);
    assert(!npu_output::ready(broken[0], 0));  // hangup, not a signaled fence
    close(broken[0]);
    assert(!npu_output::ready(broken[0], 0));
}
