// Chooses between the normal and the light motion search (../motion/mplan.py, LIGHT) while a game runs.
// Our share of the GPU says little: at a low clock it looks high although there is room. What counts is whether something
// goes wrong, that is frames of ours miss their refresh, or the game misses its own beat. Whether a lighter search would
// help then is only known by trying, as with the lead (pace.hpp): without an effect the normal one comes back, and the next
// try waits longer.
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>

struct Ease {
    static constexpr int64_t SEC = 1000000000, WINDOW = 3 * SEC, WAIT = 30 * SEC, WAIT_MAX = 640 * SEC, STAY = 30 * SEC;
    static constexpr int SUMS = 32;

    bool on = false;     // set when there is a light plan
    bool light = false;  // what is wanted now
    int tries = 0, kept = 0;
    std::function<double()> load;  // how busy the GPU is, 0 to 1, or negative if the device does not tell
    static constexpr double BUSY = .6;  // with less to do it is not the GPU that is late

    // One window. `stumble`: how uneven the game runs. At an even rate four intervals in a row take one of two neighbouring
    // numbers of refreshes, also at rates that do not fit the screen (24 fps video: 2, 3, 2, 3). Counted are all others.
    struct Seen { double miss = 0, stumble = 0, rate = 0; };
    int made = 0, missed = 0, pictures = 0, gaps = 0, sum[SUMS] = {};
    int64_t start = 0;
    int last[3] = {}, known = 0;  // intervals before this one

    Seen before, sumOfTry;         // the bad windows that led to a try, the windows of the try
    int bad = 0, calm = 0, windows = 0;
    bool trying = false, begun = false;  // begun: the first window since the overlay is there has passed
    int64_t changed = 0, next = 0, wait = WAIT, stay = STAY, back = -(int64_t(1) << 62);

    static bool wrong(const Seen& s) { return s.miss >= .05 || s.stumble >= .12; }
    static bool fine(const Seen& s) { return s.miss < .03 && s.stumble < .06; }  // some devices lose 1 % all the time

    void clear(int64_t t) {
        made = missed = pictures = gaps = 0;
        std::fill(sum, sum + SUMS, 0);
        start = t;
    }

    // The screen rests or has a new refresh rate: what is in the window no longer fits.
    void restart() {
        clear(0);
        known = 0;
        bad = calm = 0;
        begun = false;
    }

    void frame(bool miss) { ++made, missed += miss; }  // an interpolated frame was seen, or never shown

    // A new picture of the game at t, `gap` refreshes after the one before.
    void picture(int64_t t, int gap) {
        if (!on) return;
        if (!start || gap > 8) {  // a loading screen, a menu
            clear(t);
            known = 0;
            return;
        }
        ++pictures;
        if (known == 3) ++gaps, ++sum[std::min(gap + last[0] + last[1] + last[2], SUMS - 1)];
        else ++known;
        last[0] = last[1], last[1] = last[2], last[2] = gap;
        if (t - start < WINDOW) return;
        Seen s;
        s.rate = pictures / (double(t - start) / 1e9);
        if (made >= 30) s.miss = double(missed) / made;
        int even = 0;
        for (int k = 1; k < SUMS; ++k) even = std::max(even, sum[k - 1] + sum[k]);
        if (gaps >= 30) s.stumble = double(gaps - even) / gaps;
        clear(t);
        if (begun) window(s, t);  // the start is never smooth
        begun = true;
    }

    void window(const Seen& s, int64_t t) {
        if (!light) {
            before = bad && wrong(s) ? mean(before, s) : s;
            bad = wrong(s) ? bad + 1 : 0;
            const bool again = t - back < STAY;  // it was needed after all
            if (t < next || bad < (again ? 1 : 2)) return;
            const double l = load ? load() : -1;
            if (l >= 0 && l < BUSY) return;
            if (again) stay = std::min(stay * 2, WAIT_MAX);
            else stay = STAY, ++tries;
            trying = !again;
            change(true, t);
        } else if (trying) {
            if (++windows == 1) return;  // frames planned before the change
            sumOfTry = windows == 2 ? s : mean(sumOfTry, s);
            if (windows < 3) return;
            trying = false;
            // either is enough: much fewer misses, or a faster and more even game and no more misses
            const bool fewer = before.miss >= .05 && sumOfTry.miss * 3 <= before.miss * 2;
            const bool faster = sumOfTry.rate >= before.rate * 1.04 && sumOfTry.stumble <= before.stumble && sumOfTry.miss <= before.miss + .02;
            if (fewer || faster) {
                ++kept;
                wait = WAIT;
                return;
            }
            next = t + wait;
            wait = std::min(wait * 2, WAIT_MAX);
            change(false, t);
        } else {
            calm = fine(s) ? calm + 1 : 0;
            if (t - changed < stay || calm < 3) return;
            back = t;
            change(false, t);
        }
    }

    static Seen mean(const Seen& a, const Seen& b) { return {(a.miss + b.miss) / 2, (a.stumble + b.stumble) / 2, (a.rate + b.rate) / 2}; }

    void change(bool to, int64_t t) {
        light = to;
        changed = t;
        bad = calm = windows = 0;
    }
};
