// Decides when there is nothing to interpolate: the screen already shows a new picture in most refreshes (a launcher that
// scrolls at 120 fps, a 60 fps game while the screen runs at 60 Hz). Then the overlay and the mirror go away, and the
// mirror comes back now and then for a short look at the rate.
#pragma once
#include <cstdint>

struct Rest {
    static constexpr int FULL = 60, LOOK = 12;       // pictures that decide to rest, to go on
    static constexpr int64_t PAUSE = 500000000;      // without a mirror between two looks
    enum State { WORK, AWAY, LOOKING } state = WORK;  // AWAY: no mirror. LOOKING: mirror, but no overlay
    int n = 0, sum = 0;   // pictures in this round, refreshes they took
    int64_t until = 0;
    double mean = 1;      // refreshes per picture when it last decided

    // Gaps count refreshes. Discard the interval spanning a rate change too.
    void rateChanged() {
        n = -1;
        sum = 0;
    }

    void to(State s, int64_t t) {
        state = s;
        n = s == LOOKING ? -1 : 0;  // the first picture of a look came after a pause
        sum = 0;
        until = t + PAUSE;
    }

    // A new picture, `gap` refreshes after the one before. True if the state has changed.
    bool picture(int gap, int64_t t) {
        if (state == AWAY) return false;
        if (n >= 0 && gap > 8) n = sum = 0;  // the screen was still
        else if (++n > 0) sum += gap < 1 ? 1 : gap;
        if (state == WORK) {
            if (n < FULL) return false;
            const bool full = sum * 10 < n * 14;  // above 86 fps at 120 Hz
            mean = double(sum) / n;
            n = sum = 0;
            if (full) to(AWAY, t);
            return full;
        }
        if (n < LOOK) return false;
        mean = double(sum) / n;
        to(sum * 10 >= n * 16 ? WORK : AWAY, t);  // below 75 fps at 120 Hz
        return true;
    }

    // Without pictures, too. True if the state has changed.
    bool time(int64_t t) {
        if (state != AWAY || t < until) return false;
        to(LOOKING, t);
        return true;
    }
};
