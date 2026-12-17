// clang++ -std=c++17 sift_test.cpp; with a log of "C <time> <gap> <changed>" lines: ./a.out <log> <cells> <refresh ns>
#include "sift.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>

static int bad = 0;
#define CHECK(c) do { if (!(c)) ++bad, std::printf("FAILED line %d: %s\n", __LINE__, #c); } while (0)

int main(int argc, char** argv) {
    constexpr int64_t R = 8333333;
    if (argc > 3) {
        FILE* f = std::fopen(argv[1], "r");
        char l[4096];
        Sift s;
        const int64_t r = atoll(argv[3]);
        int64_t last = 0;
        int in = 0, held = 0;
        std::map<int, int> was, is;
        int64_t before = 0;
        while (std::fgets(l, sizeof l, f)) {
            long long t; int g; unsigned d;
            if (std::sscanf(l, "C %lld %d %u", &t, &g, &d) != 3) continue;
            ++in;
            if (d) { if (before) ++was[std::min(Sift::refreshes(t - before, r), 9)]; before = t; }
            if (s.hold(t, r, d, unsigned(atoi(argv[2])))) { ++held; continue; }
            if (last) ++is[std::min(Sift::refreshes(t - last, r), 9)];
            last = t;
        }
        std::printf("%d captures, %d held\nbefore:", in, held);
        for (auto [a, b] : was) std::printf(" %d:%d", a, b);
        std::printf("\nafter: ");
        for (auto [a, b] : is) std::printf(" %d:%d", a, b);
        std::puts("");
        return 0;
    }
    std::mt19937 g(1);
    const auto pick = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(g); };
    const unsigned cells = 455000;
    {   // 30 fps video, something small every 6 refreshes
        Sift s;
        int passed = 0, lost = 0;
        for (int i = 1; i < 4000; ++i) {
            const bool v = i % 4 == 1, u = i % 6 == 0;
            if (!v && !u) continue;
            const bool h = s.hold(i * R, R, v ? unsigned(pick(50000, 400000)) : unsigned(pick(12000, 25000)), cells);
            if (i > 100) passed += !v && !h, lost += v && h;
        }
        CHECK(passed == 0);
        CHECK(lost == 0);
    }
    {   // the video stops: the small changes have to pass, after a quarter of a second at most
        Sift s;
        for (int i = 1; i < 400; i += 4) s.hold(i * R, R, 200000, cells);
        int held = 0;
        for (int i = 402; i < 1000; i += 3) held += s.hold(i * R, R, 15000, cells);
        CHECK(held <= 8);
    }
    for (const int beat : {1, 2, 3, 4}) {  // a game whose pictures change by very different amounts, on its beat
        Sift s;
        int held = 0;
        for (int i = 1; i < 4000; i += beat) held += s.hold(i * R, R, unsigned(pick(1000, 400000)), cells);
        CHECK(held == 0);
    }
    for (const auto& [a, b] : {std::pair{1, 3}, {3, 5}}) {  // and off its beat, with changes of similar size
        Sift s;
        int held = 0, t = 0;
        for (int i = 0; i < 2000; ++i) held += s.hold((t += pick(0, 3) ? (a + b) / 2 : pick(0, 1) ? a : b) * R, R, unsigned(pick(150000, 250000)), cells);
        CHECK(held == 0);
    }
    {   // from 30 to 60 fps at once
        Sift s;
        for (int i = 1; i < 400; i += 4) s.hold(i * R, R, 200000, cells);
        int held = 0;
        for (int i = 403; i < 1000; i += 2) held += s.hold(i * R, R, 110000, cells);
        CHECK(held == 0);
    }
    std::puts(bad ? "FAILED" : "ok");
    return bad != 0;
}
