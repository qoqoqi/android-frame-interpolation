// clang++ -std=c++17 live/intake_test.cpp -o t && ./t
#include <cstdio>
#include <cstdlib>
#include "intake.hpp"
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

// A game queues a picture every `gap` ms, each finished `draw` ms later. We take one, wait until it is finished, take the next.
static int lost(int gap, int draw, bool newest) {
    int taken = 0, last = -1;
    for (int t = 0; t < 10000;) {
        const int top = t / gap;  // the newest queued
        if (top == last) { ++t; continue; }
        const int first = last + 1;
        const auto done = [&](size_t i) { return (first + int(i)) * gap + draw <= t; };
        const int k = newest ? top : first + int(Intake::pick(size_t(top - last), done));
        last = k, ++taken;
        t = std::max(t, k * gap + draw);
    }
    return 10000 / gap - taken;
}

int main() {
    CHECK(Intake::pick(3, [](size_t) { return false; }) == 0);
    CHECK(Intake::pick(3, [](size_t i) { return i < 2; }) == 1);
    CHECK(Intake::pick(1, [](size_t) { return true; }) == 0);
    CHECK(lost(19, 55, true) > 250);   // as it was
    CHECK(lost(19, 55, false) < 5);
    CHECK(lost(16, 5, false) < 2 && lost(33, 20, false) < 2);

    const int64_t r = 8333333;
    Intake a;
    for (int i = 0; i < 100; ++i) a.ready(5000000 + i % 3 * 1000000, r);
    CHECK(a.behind == 0);
    int changes = 0;
    int64_t was = 0;
    for (int i = 0; i < 300; ++i) a.ready(55000000 + i % 5 * 1000000, r), changes += a.behind != was, was = a.behind;
    CHECK(a.behind > 44000000 && a.behind < 52000000 && changes <= 2);
    for (int i = 0; i < 60; ++i) a.ready(4000000, r);
    CHECK(a.behind == 0);

    // 50 fps queued unevenly: as they come while the game is not behind, evenly while it is
    Intake b;
    int64_t t = 0, before = 0, worst = 0;
    for (int i = 0; i < 300; ++i) {
        const int64_t q = 1000000000 + i * int64_t(20000000) + (i % 3 == 0 ? 9000000 : i % 3 == 1 ? -8000000 : 0);
        if (i < 50) { CHECK(b.stamp(uint64_t(i), q) == q); continue; }
        b.ready(53000000, r);
        before = t, t = b.stamp(uint64_t(i), q);
        if (i > 80) worst = std::max(worst, std::abs(t - before - 20000000));
        CHECK(t > before);
    }
    CHECK(worst < 2500000);
    std::printf("worst step off by %.1f ms\n", double(worst) / 1e6);
    // A picture too many under way: drawn in time, but ours is ready only long after it, ten times running. Left out once, then not again at once.
    Intake c;
    int left = 0;
    for (int i = 0; i < 60; ++i) left += c.stuck(6000000, 9000000, 16666667);
    CHECK(left == 0);
    for (int i = 0; i < 10; ++i) left += c.stuck(6000000, 20000000, 16666667);
    CHECK(left == 1);
    for (int i = 0; i < 300; ++i) left += c.stuck(6000000, 20000000, 16666667);
    CHECK(left >= 2 && left <= 5);
    left = 0;
    for (int i = 0; i < 100; ++i) left += c.stuck(20000000, 40000000, 16666667);  // the game itself is the slow one
    CHECK(left == 0);
    std::printf("intake ok\n");
}
