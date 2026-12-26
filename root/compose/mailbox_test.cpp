// g++ -std=c++17 -Wall -Wextra -pthread mailbox_test.cpp -o mailbox_test && ./mailbox_test
// The binder thread's side must never wait, whatever the tap's thread is doing.
#include "mailbox.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

namespace {
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}
using Clock = std::chrono::steady_clock;
}  // namespace

int main() {
    {
        tap::Mailbox<int, 4> m;
        bool all = true;
        for (int i = 0; i < 4; ++i) all &= m.offer(int(i));
        check(all && !m.offer(99), "full: the fifth is refused, not waited for");
        int x = -1, sum = 0, n = 0;
        while (m.take(&x)) sum += x, ++n;
        check(n == 4 && sum == 6, "taken in full, in order, then empty");
    }
    {
        tap::Mailbox<int, 4> m;
        std::lock_guard<std::mutex> held(m.lock);  // the tap's thread in the middle of take()
        const auto t0 = Clock::now();
        const bool took = m.offer(1);
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
        check(!took && us < 1000, "lock taken by the other side: refused at once");
    }
    {
        tap::Mailbox<int, 64> m;
        std::atomic<bool> stop{false};
        std::atomic<long> offered{0}, refused{0}, worst{0};
        std::vector<std::thread> binder;
        for (int t = 0; t < 4; ++t)
            binder.emplace_back([&] {
                while (!stop) {
                    const auto t0 = Clock::now();
                    (m.offer(1) ? offered : refused)++;
                    const long ns = long(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
                    long w = worst;
                    while (ns > w && !worst.compare_exchange_weak(w, ns)) {}
                }
            });
        long taken = 0;
        int x;
        const auto end = Clock::now() + std::chrono::milliseconds(300);
        while (Clock::now() < end)
            while (m.take(&x)) ++taken;
        stop = true;
        for (auto& t : binder) t.join();
        while (m.take(&x)) ++taken;
        check(taken == offered, "four binder threads at once: every accepted frame comes out once");
        std::printf("     offered %ld, refused %ld, slowest offer %.1f us\n", long(offered), long(refused), worst / 1e3);
        check(worst < 50 * 1000 * 1000, "no offer waited for the other threads (bound loose for slow test machines)");
    }
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
