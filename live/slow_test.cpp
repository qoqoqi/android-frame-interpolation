#include "slow.hpp"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAILED: %s\n", what);
        std::exit(1);
    }
}

// Pictures with these gaps, in refreshes of r, over and over. Returns after how many the state changed, 0 if it did not.
static int feed(Slow& s, int64_t r, std::initializer_list<int> gaps, int count) {
    int changed = 0, i = 0;
    while (i < count)
        for (const int g : gaps) {
            if (i++ == count) break;
            if (s.picture(g * r) && !changed) changed = i;
        }
    return changed;
}

int main() {
    const int64_t r120 = 8333333, r60 = 16666667, r144 = 6944444, r90 = 11111111;
    {
        Slow s;
        check(!feed(s, r120, {4}, 200) && !s.paused, "off: never pauses");
    }
    for (const int64_t r : {r60, r90, r120, r144}) {
        Slow s;
        s.on = true;
        const int slow = int(33333333.0 / double(r) + .5), fast = int(16666667.0 / double(r) + .5);
        check(feed(s, r, {slow}, 100) == Slow::ENTER && s.paused, "30 fps pauses after a second");
        const int back = feed(s, r, {fast}, 100);
        check(back > 0 && back <= Slow::LEAVE && !s.paused, "60 fps goes on within a few pictures");
    }
    {
        Slow s;
        s.on = true;
        check(!feed(s, r120, {2}, 300), "a 60 fps game stays");
        check(!feed(s, r120, {2, 2, 4, 2, 2, 2}, 300), "a stumbling 60 fps game stays");
        check(!feed(s, r120, {3}, 300), "40 fps stays");
    }
    {
        Slow s;
        s.on = true;
        check(feed(s, r120, {4, 3, 5, 4}, 100) && s.paused, "30 fps with jitter pauses");
        check(!feed(s, r120, {3, 5, 4}, 100) && s.paused, "and stays paused");
        check(!feed(s, r120, {4, 4, 2, 4, 4, 4, 4, 4}, 200) && s.paused, "one short gap now and then does not go on");
        check(!s.picture(2000000000) && s.paused, "a still screen keeps the pause");
        check(!feed(s, r120, {4}, 40) && s.paused, "and 30 fps after it");
        s.picture(2000000000);
        check(feed(s, r120, {2}, 40) == Slow::LEAVE && !s.paused, "60 fps after it goes on");
    }
    {
        Slow s;
        s.on = true;
        check(feed(s, r60, {1, 3}, 100) == 0 || s.paused, "uneven captures of 30 fps at 60 Hz");
        feed(s, r60, {2}, 100);
        check(s.paused, "even ones pause");
    }
    {
        Slow s;
        s.on = true;
        check(feed(s, r120, {5}, 100) && s.paused, "24 fps pauses too");
    }
    std::puts("pause in slow scenes ok");
}
