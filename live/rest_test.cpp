// clang++ -std=c++17 rest_test.cpp -o rest_test && ./rest_test
#include "rest.hpp"
#include <cstdio>
#include <cstdlib>
#include <utility>
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

constexpr int64_t R = 8333333;
struct Screen {
    Rest r;
    int64_t t = 0, worked = 0;
    // pictures with the given repeating gaps for `s` seconds; returns the seconds until the state was `want`, or -1
    double play(const int* gaps, int n, double s, Rest::State want) {
        const int64_t start = t;
        double at = -1;
        for (int k = 0; double(t - start) < s * 1e9; ++k) {
            const int g = gaps[k % n];
            t += g * R;
            r.time(t);
            r.picture(g, t);
            if (r.state == Rest::WORK) worked += g * R;
            if (at < 0 && r.state == want) at = double(t - start) / 1e9;
        }
        return at;
    }
};

int main() {
    const int f120[] = {1}, f94[] = {1, 1, 1, 2}, f60[] = {2}, f60rough[] = {1, 3, 2, 2, 1, 3}, f40[] = {3}, f30[] = {4}, f70[] = {2, 2, 1, 2, 2, 2, 1};
    for (const auto& [g, n] : {std::pair{f120, 1}, {f94, 4}}) {
        Screen s;
        const double a = s.play(g, n, 10, Rest::AWAY);
        CHECK(a > 0.4 && a < 0.8);
        s.worked = 0;
        s.play(g, n, 10, Rest::AWAY);
        CHECK(s.worked == 0);  // stays at rest
        CHECK(s.play(f60, 1, 5, Rest::WORK) < 0.9);  // and comes back for a game
        CHECK(s.r.state == Rest::WORK);
    }
    for (const auto& [g, n] : {std::pair{f60, 1}, {f60rough, 6}, {f40, 1}, {f30, 1}, {f70, 7}}) {
        Screen s;
        CHECK(s.play(g, n, 30, Rest::AWAY) < 0);
    }
    Screen s;  // short scrolls with pauses between them never reach a decision
    for (int k = 0; k < 10; ++k) {
        CHECK(s.play(f120, 1, 0.4, Rest::AWAY) < 0);
        s.t += 100 * R;
        s.r.picture(100, s.t);
    }
    std::puts("ok");
}
