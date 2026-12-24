// Shows the pictures of a game at its own beat. They reach us a refresh early or late now and then, and shown just as they
// come that is judder. So the beat is estimated, real frames stay on it, and a late picture uses up slack instead of
// moving everything: first the room between the interpolated frame and the real one, then at most SLACK refreshes of
// extra delay. The extra delay goes away again once it was not needed for a while. All in refreshes, after the capture + lead.
#pragma once
#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

struct Even {
    static constexpr int SLACK = 1, STILL = 8;
    static constexpr size_t WINDOW = 24;
    static constexpr int CALM = 60, CALM_MAX = 960, BACK = 4;

    // When to show them; mid < 0: no interpolated frame. `from`: when the real frame before was shown.
    struct Slot { int mid, real, from = 0; };
    bool on = true;
    // A new picture in every refresh, not one between two real frames: at 30 fps three of them. For that the real frame waits a
    // refresh more, as nothing can be shown before it was captured. Up to `most` refreshes a beat; a slower game gets one picture.
    bool more = false;
    double most = 4.5;
    // A game right at a limit (48 fps at 120 Hz) would cross it many times a minute. So once the beat is known, it has to go
    // well past the limit to change that, and what counts is the mean, in which an early and a late capture cancel out.
    static constexpr double PAST = .2;
    bool filling = false;
    bool full(double p) const {
        double past = 0;
        if (gaps.size() == WINDOW) p = std::accumulate(gaps.begin(), gaps.end(), 0.) / WINDOW, past = filling ? PAST : -PAST / 2;
        return more && p > 2.5 - past && p <= most + past;
    }
    bool fills() const { return more && filling; }  // whether the last step() did

    std::vector<int> gaps;
    size_t at = 0;
    double late = 0;  // how much later than usual (half a beat after the interpolated frame) the real one is shown
    int before = 0;   // the last real frame
    int n = 0, wait = CALM;
    double lo = 9, hi = -9;
    int under = 0, over = 0;  // so many in a row below or above the usual delay
    bool held = false;        // a late picture has asked for the extra delay
    bool pulled = false;  // the extra delay was taken away lately

    void look() { n = 0, lo = 9, hi = -9; }
    void restart() {
        gaps.clear();
        at = 0, late = 0, before = 0, wait = CALM, pulled = held = filling = false, under = over = 0;
        look();
    }

    double beat() const {
        std::vector<int> s(gaps);
        std::sort(s.begin(), s.end());
        // Alternating early/late captures can straddle a beat without ever
        // landing on it. The upper median alone would discard the lower half.
        // Two samples after a reset (e.g. 2,4) cannot establish a recurring pattern.
        const int m = s[s.size() / 2];
        if (s.size() >= 4 && m - s[(s.size() - 1) / 2] == 2 && s.back() - s.front() == 2)
            return m - 1;
        int c = 0, sum = 0;
        for (const int g : s)
            if (std::abs(g - m) <= 1) ++c, sum += g;
        const double p = double(sum) / c;
        return std::abs(p - std::round(p)) < .15 ? std::round(p) : p;
    }

    // A new picture, `gap` refreshes after the one before.
    Slot step(int gap, bool isolatedHold = false) {
        if (!on) return gap >= 2 && gap <= STILL ? Slot{0, gap / 2} : Slot{-1, 0};
        if (gap < 1 || gap > STILL) {
            restart();
            return {-1, 0};
        }
        if (gaps.size() < WINDOW) gaps.push_back(gap);
        else gaps[at++ % WINDOW] = gap;
        // Above half the panel rate a fractional beat can alternate between one and two
        // refreshes. Keep the real frame one slot back so the next two-refresh gap can
        // always be filled. A run of single gaps alone needs no initial delay.
        const int start = before - gap;
        const auto range = std::minmax_element(gaps.begin(), gaps.end());
        if (*range.first == 1 && *range.second == 2) {
            before = std::max(start + 1, gap - 1);
            late = 0;
            held = pulled = filling = false;
            under = over = 0;
            wait = CALM;
            look();
            return {gap == 2 && start < 0 ? 0 : -1, before, start};
        }
        const double p = beat();
        const bool fill = filling = full(p);
        const int half = fill ? int(std::ceil(std::min(p, most + PAST) - .01)) - 1 : int(p / 2);  // the usual delay of the real frame
        const double least = std::min(0, 1 - half);
        double e = late + p - gap;
        if (e < least - .01) {  // too late even for the slack
            if (pulled) wait = std::min(wait * 2, CALM_MAX);
            pulled = false, held = true;
            e = least;
            look();
        }
        e = std::min(e, double(SLACK));
        int real = std::max({int(std::floor(half + e + .5)), start + 1, 0});
        // A held 60 fps picture costs four refreshes at 120 Hz. If we already
        // have the spare tick, split them 2+2. Spending it here gives 2+1 now
        // and 3+2 at the next hold. The usual calm window still retires it.
        if (isolatedHold && gap == 4 && p == 2 && before == 2 && late == 1)
            real = 2, e = 1;
        // The interpolated frame is made from this capture and cannot be shown before it (slot 0). A real frame that is placed
        // so early that the middle between it and the one before lies before the capture leaves the interpolated frame at 0,
        // off the middle: 3 + 1 refreshes instead of 2 + 2, in every frame until the beat has moved by a refresh (BACK of them).
        // Wait one refresh more instead: one longer gap, not a row of uneven ones.
        while (real - start >= 2 && real - (real - start) / 2 < 0) {
            ++real, ++e;
            // Only retain slack for two-sided jitter. A fixed 30 fps timer
            // on a slightly faster 120 Hz panel occasionally needs five
            // refreshes without a compensating three. Leave that path alone.
            if (before > 0 && gap == p + 1 && *range.first == p - 1 && *range.second == gap)
                held = true;
        }
        int mid = std::max(0, fill ? start + 1 : real - (real - start) / 2);
        if (real - start < 2 || mid <= start || mid >= real) mid = -1;
        ++n, lo = std::min(lo, e), hi = std::max(hi, e);
        under = e <= -.6 ? under + 1 : 0, over = e >= .6 ? over + 1 : 0;
        // not jitter but a game a little slower or faster than the screen
        if (under >= (fill ? BACK / 2 : BACK) || (over >= BACK && !held)) {
            e += under ? 1 : -1;
            under = over = 0;
            look();
        } else if (n >= wait) {
            if (lo >= .6) e -= 1, pulled = true, held = false;
            else if (pulled) {
                pulled = false;
                if (hi < .6) wait = CALM;
            }
            look();
        }
        late = e, before = real;
        return {mid, real, start};
    }
};
