// Pauses interpolation while the game shows 30 fps or less: some games run at 60 but play their cutscenes at a fixed 30,
// and the user would rather see those as they are (an experiment, off by default). Only the pictures in between are left
// out, the overlay stays, so that it goes on as soon as the game is fast again. Times, not refreshes: the same on every screen.
#pragma once
#include <cstddef>
#include <cstdint>

struct Slow {
    static constexpr int ENTER = 30, LEAVE = 8;                  // pictures that decide to pause, to go on
    static constexpr int64_t SLOW_NS = 29000000, FAST_NS = 25000000;  // a mean of 34.5 fps or less pauses, above 40 goes on
    static constexpr int64_t STILL_NS = 100000000;               // longer without a picture: the screen stood still
    bool on = false, paused = false;
    int64_t gaps[ENTER] = {};
    int n = 0;      // gaps in a row without a still screen, up to ENTER
    size_t at = 0;

    int64_t mean(int k) const {
        int64_t sum = 0;
        for (int i = 1; i <= k; ++i) sum += gaps[(at + ENTER - size_t(i)) % ENTER];
        return sum / k;
    }

    // A new picture, `gap` ns after the one before. True if paused has changed.
    bool picture(int64_t gap) {
        if (!on) return false;
        if (gap <= 0 || gap > STILL_NS) {  // says nothing about the rate, and a still moment in a cutscene ends nothing
            n = 0;
            return false;
        }
        gaps[at] = gap;
        at = (at + 1) % ENTER;
        if (n < ENTER) ++n;
        const bool to = paused ? n < LEAVE || mean(LEAVE) >= FAST_NS : n == ENTER && mean(ENTER) >= SLOW_NS;
        if (to == paused) return false;
        paused = to;
        return true;
    }
};
