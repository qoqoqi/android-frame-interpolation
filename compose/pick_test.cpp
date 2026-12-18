// g++ -std=c++17 -Wall -Wextra pick_test.cpp -o pick_test && ./pick_test
#include "pick.hpp"
#include <cstdio>

namespace {
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}
constexpr int64_t MS = 1000000;

// Plays layers with their sizes and frame intervals (ms, 0: silent) from `from` to `to` ms, in time order.
// Returns how many frames of each were forwarded in the last second.
struct Layer { uint64_t id; uint32_t w, h; int every; };
void play(tap::Pick& p, const Layer* ls, int n, int from, int to, int* fwd) {
    for (int i = 0; i < n; ++i) fwd[i] = 0;
    for (int t = from; t < to; ++t)
        for (int i = 0; i < n; ++i)
            if (ls[i].every && t % ls[i].every == 0 && p.frame(ls[i].id, ls[i].w, ls[i].h, t * MS) && t >= to - 1000) ++fwd[i];
}
}  // namespace

int main() {
    {
        tap::Pick p;
        const Layer ls[] = {{1, 1920, 1080, 33}, {2, 300, 100, 50}};
        int f[2];
        play(p, ls, 2, 0, 3000, f);
        check(f[0] >= 29 && f[1] == 0, "the game and a small button layer: only the game is forwarded");
    }
    {
        tap::Pick p;
        const Layer one[] = {{1, 1920, 1080, 16}};
        int f[2];
        play(p, one, 1, 0, 990, f);
        check(f[0] == 0, "nothing in the first second: not yet known to be steady");
        play(p, one, 1, 990, 3000, f);
        check(f[0] >= 60, "then all of it");
    }
    {
        tap::Pick p;
        const Layer ls[] = {{1, 1920, 1080, 33}, {2, 1280, 720, 33}};
        int f[2];
        play(p, ls, 2, 0, 3000, f);
        check(f[0] >= 29 && f[1] == 0, "two steady layers: the larger");
        const Layer later[] = {{1, 1920, 1080, 33}, {2, 2048, 1152, 33}};
        play(p, later, 2, 3000, 5000, f);
        check(f[0] >= 29 && f[1] == 0, "the other grows by less than half: no flipping");
    }
    {
        tap::Pick p;
        const Layer a[] = {{1, 1920, 1080, 33}, {2, 640, 360, 0}};
        int f[2];
        play(p, a, 2, 0, 3000, f);
        const Layer b[] = {{1, 1920, 1080, 0}, {2, 640, 360, 16}};
        play(p, b, 2, 3000, 6000, f);
        check(f[1] >= 60, "the game layer stops (a video starts): the one still moving takes over");
        const Layer c[] = {{1, 1920, 1080, 33}, {2, 640, 360, 16}};
        play(p, c, 2, 6000, 9000, f);
        check(f[0] >= 29 && f[1] == 0, "the game comes back, much larger: it takes over again");
    }
    {
        tap::Pick p;
        int f[1];
        for (uint64_t id = 1; id <= 20; ++id) {  // a game that makes a new layer for every scene
            const Layer l[] = {{id, 1920, 1080, 16}};
            play(p, l, 1, int(id) * 3000, int(id) * 3000 + 3000, f);
        }
        check(f[0] >= 60, "layers come and go: still forwarded after many replacements");
    }
    {
        tap::Pick p;
        const Layer ls[] = {{1, 1920, 1080, 105}};  // 9.5 frames a second, just under MIN
        int f[1];
        play(p, ls, 1, 0, 5000, f);
        check(f[0] == 0, "a layer slower than MIN is not counted as steady because of a long window");
    }
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
