#include "latency.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
constexpr int64_t tick = 8'333'333;
constexpr int64_t start = 1'000'000'000;

void check(bool value, const char* description) {
    if (!value) {
        std::fprintf(stderr, "FAIL %s\n", description);
        std::exit(1);
    }
    std::printf("ok %s\n", description);
}
}

int main() {
    check(Latency::missedSlot(start, start + 2*tick, start, tick), "timely FIFO submission misses a refresh");
    check(!Latency::missedSlot(start, start + tick, start, tick), "normal FIFO cadence");
    check(!Latency::missedSlot(start, start + 2*tick, start + 1, tick), "late input is not a FIFO miss");
    check(!Latency::missedSlot(0, start, start - tick, tick), "no miss across a reset");
    Latency pace;
    int64_t stamp = start;
    for (int i = 0; i < 35; ++i, stamp += 2*tick) pace.capture(stamp, tick);
    check(!pace.active, "startup retains scheduled presentation");
    pace.capture(stamp, tick);
    check(pace.active, "established 60 fps at 120 Hz uses low latency");

    for (int i = 0; i < 7; ++i) pace.presented(4*tick, tick);
    check(!pace.skip(stamp, 2), "wait for presentation feedback");
    pace.presented(4*tick, tick);
    check(pace.skip(stamp, 2), "trim a growing queue");
    check(!pace.skip(stamp, 1) && !pace.skip(stamp, 4), "keep a pair at a cadence change");
    pace.skipped(stamp);
    for (int i = 0; i < 8; ++i) pace.presented(4*tick, tick);
    check(!pace.skip(stamp + 100'000'000, 2), "do not trim twice in 200 ms");

    stamp += 4*tick;
    pace.capture(stamp, tick);
    for (int i = 0; i < 15; ++i, stamp += 2*tick) pace.capture(stamp + 2*tick, tick);
    check(pace.active && !pace.skip(stamp, 2), "protect queue headroom after an input stall");
    for (int i = 0; i < 40; ++i) pace.presented(5*tick, tick);
    check(pace.skip(stamp, 2), "a large queue still drains after a stall");

    for (int i = 0; i < 20; ++i) {
        stamp += 4*tick;
        pace.capture(stamp, tick);
    }
    check(!pace.active, "fall back to scheduled presentation at sustained 30 fps");
    auto run = [&](double seconds, int gap) {
        int changes = 0;
        for (int64_t end = stamp + int64_t(seconds * 1e9); stamp < end;) {
            const bool was = pace.active;
            stamp += gap*tick;
            pace.capture(stamp, tick);
            changes += was != pace.active;
        }
        return changes;
    };
    run(9, 2);
    check(!pace.active, "a short steady stretch is not enough to come back");
    run(4, 2);
    check(pace.active, "reenter low latency when 60 fps returns");
    {   // a game that wavers all the time, for half an hour: 3 s at 60 fps, 3 s at 40 fps
        int changes = 0;
        for (int i = 0; i < 300; ++i) changes += run(3, 2) + run(3, 3);
        check(changes <= 2, "the window does not change back and forth with a wavering rate");
        // 15 s steady, 3 s not
        changes = 0;
        for (int i = 0; i < 100; ++i) changes += run(15, 2) + run(3, 3);
        check(changes <= 8, "nor with one that is steady for a while");
        run(200, 2);
        check(pace.active, "a long steady stretch brings it back");
        pace.reset(stamp, true);
        run(1, 2);
        check(pace.active, "at once after a pause");
    }
    pace.capture(stamp + 2*tick, 2*tick);
    check(!pace.active && pace.shown == 0, "refresh change invalidates cadence and feedback");
}
