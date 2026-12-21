#include "../../live/even.hpp"
#include "trim30.h"
#ifdef NDEBUG
#error "Assertions must be enabled"
#endif
#include <cassert>
#include <cstdio>

int main() {
    constexpr int64_t tick = 8300000;
    constexpr int64_t stamp = 100 * tick;
    // Duo trace after a reset. One short capture, then a regular four-tick
    // source. Even retains its slack as the estimated beat rounds up to 4.
    Even e;
    for (int gap : {3, 4, 4, 4, 4, 4}) e.step(gap);
    auto slot = e.step(4);
    assert(e.beat() == 4.0 && slot.mid == 1 && slot.real == 3);
    const int64_t due = stamp + 34135014;
    const int64_t previous = due - 24875278;
    assert(trim30(tick, 4, 3, slot.mid, slot.real, due, stamp, previous, stamp + 619011));
    const int64_t fixed = due - tick;
    assert(std::abs(fixed - previous - 2 * tick) < 100000);
    assert(fixed + (slot.real - slot.mid) * tick == due + tick);

    // The next pair must stay on the corrected cadence, not lose a tick
    // on every frame. Preserve the normal mid-to-real spacing.
    int64_t last = fixed + 2 * tick;
    for (int i = 1; i <= 20; ++i) {
        slot = e.step(4);
        const int64_t s = stamp + 4 * tick * i;
        const int64_t candidate = due + 4 * tick * i;
        assert(trim30(tick, 4, 3, slot.mid, slot.real, candidate, s, last, s + tick / 4));
        const auto mid = candidate - tick;
        assert(mid - last == 2 * tick);
        last = mid + (slot.real - slot.mid) * tick;
        assert(last - mid == 2 * tick);
    }

    assert(!trim30(tick, 4, 3, 1, 3, due, stamp, due - 2 * tick, stamp));
    assert(!trim30(tick, 4, 3, 1, 3, due, stamp, previous, due - 2 * tick));
    assert(!trim30(tick, 4, 3, 1, 3, stamp + 3 * tick, stamp, previous, stamp));
    assert(!trim30(tick, 4, 3, 1, 3, due, stamp, 0, stamp));
    assert(!trim30(tick, 4, 3, 0, 2, due, stamp, previous, stamp));
    assert(!trim30(tick, 4, 2, 1, 3, due, stamp, previous, stamp));
    for (int gap : {1, 2, 3, 5, 6, 8})
        assert(!trim30(tick, gap, 3, 1, 3, due, stamp, previous, stamp));
    for (int hz : {60, 90, 144})
        assert(!trim30(1000000000LL / hz, 4, 3, 1, 3, due, stamp, previous, stamp));
    std::puts("trim30 OK");
}
