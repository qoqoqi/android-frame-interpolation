// All pictures one refresh late, evenly: the screen driver holds one picture too many. Each new one waits there for the one
// before it, and with something new in every refresh that never ends (the Duo). One refresh with nothing new ends it. The
// game's own pictures count as well, though they lie under ours: only one of our two, the interpolated or the real one,
// has a refresh to itself. Which one is found by trying.
#pragma once
#include <algorithm>
#include <cstdint>

struct Drain {
    static constexpr int64_t SEC = 1000000000, FIRST = SEC, MOST = 64 * SEC;
    static constexpr int ROW = 24, JUDGE = 6;  // late in a row before one is left out; seen before a try is judged

    bool real = false;  // which one is left out next
    int row = 0, seen = 0, left = 0, freed = 0;
    int64_t at = 0, pause = FIRST;
    bool trying = false;
    uint32_t from = 0;  // pictures before this one were on their way when one was left out

    bool due(int64_t t) const { return !trying && row >= ROW && t - at >= pause; }

    // One was left out at t; `next` is the id of the first picture after it.
    void leave(int64_t t, uint32_t next) {
        at = t, from = next, trying = true;
        row = seen = 0;
        ++left;
    }

    void shown(uint32_t id, bool late) {
        if (int32_t(id - from) < 0) return;
        row = late ? row + 1 : 0;
        if (!trying || ++seen < JUDGE) return;
        trying = false;
        if (row >= JUDGE - 1) real = !real, pause = std::min(pause * 2, MOST);  // that refresh was not free
        else pause = FIRST, ++freed;  // it may be late again soon; then the same helps again
    }

    void restart(uint32_t next) {
        row = seen = 0;
        trying = false;
        from = next;
    }
};
