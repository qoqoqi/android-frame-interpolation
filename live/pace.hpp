// Chooses how many refreshes ahead the interpolated frames are planned: fewer while that works, more when frames miss.
// Whether fewer would work is only known by trying: the deadline differs between devices, and the margin the driver
// reports (VK_GOOGLE_display_timing) varied from 0 to 14 ms in the same conditions. A try needs some calm seconds first,
// ends after a few misses, and every failed one makes the next wait longer.
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>

struct Pace {
    static constexpr int64_t SEC = 1000000000;
    static constexpr int64_t PROOF = 5 * SEC, GOOD = 60 * SEC, WAIT = 10 * SEC, WAIT_MAX = 640 * SEC, STUCK = 10 * SEC;
    static constexpr int ENOUGH = 60, MISSES = 3, SLOW_MISSES = 5;  // misses that end a try: within 1 s, within PROOF

    int lo = 3, hi = 3, lead = 3;
    int ups = 0, downs = 0;

    struct Seen { int64_t t; bool miss; };
    std::deque<Seen> seen;
    int64_t since = 0;  // last change
    int64_t moved = 0;  // when the lead last went down; 0 if it went up since, or that step was looked at already
    struct Level { int64_t wait = 0, pause = WAIT; } level[8];  // per lead: no try before, how long to wait after the next failure
    std::map<int64_t, int> known;  // per refresh (0.1 ms steps): the lead that held there

    void set(int low, int high) { lo = low, hi = lead = high; }

    // The refresh rate has changed: what was learned no longer holds.
    void restart() {
        lead = hi;
        since = moved = 0;
        seen.clear();
        for (Level& l : level) l = {};
    }

    // The refresh rate changes at t from one refresh (ns) to another. A rate seen before starts again at the lead that held
    // there (a hot device goes from 120 to 60 Hz and back), a new one at the highest. A step down that had not proven
    // itself yet is not kept.
    void rate(int64_t t, int64_t from, int64_t to) {
        known[from / 100000] = moved && t - moved < PROOF ? std::min(lead + 1, hi) : lead;
        restart();
        if (const auto it = known.find(to / 100000); it != known.end()) lead = std::clamp(it->second, lo, hi);
    }

    // The overlay is back after a pause at the same refresh rate. What was learned still holds, only the window of misses
    // starts again. A step down that had not proven itself yet is taken back, to be tried again later.
    void resume(int64_t t) {
        if (moved && t - moved < PROOF && lead < hi) ++lead;
        since = moved = 0;
        seen.clear();
    }

    // One interpolated frame planned with `with`: shown at t, or never shown (t: when that became known).
    void frame(int64_t t, int with, bool miss) {
        if (lo == hi || with != lead) return;  // planned before the last change
        if (!since) since = t;
        seen.push_back({t, miss});
        while (seen.front().t < t - PROOF) seen.pop_front();
        if (lead < hi) {
            const auto n = std::count_if(seen.begin(), seen.end(), [&](const Seen& s) { return s.miss && s.t > t - SEC; });
            const auto all = std::count_if(seen.begin(), seen.end(), [](const Seen& s) { return s.miss; });
            Level& l = level[lead];
            if (n >= MISSES || all >= SLOW_MISSES) {
                l.wait = t + l.pause;
                l.pause = std::min(l.pause * 2, WAIT_MAX);
                change(lead + 1, t);
                ++ups;
                return;
            }
            if (t - since > GOOD) l.pause = WAIT;
        }
        if (lead > lo && t >= level[lead - 1].wait && t - since >= PROOF && int(seen.size()) >= ENOUGH) {
            const auto bad = std::count_if(seen.begin(), seen.end(), [](const Seen& s) { return s.miss; });
            // misses that stay for long are no reason to keep the high lead: with a new frame in every refresh it can be the
            // worse one (Duo, 60 to 120: 3 to 17 % late with 3, none with 2)
            if (size_t(bad) * 300 <= seen.size() || t - since >= STUCK) {
                change(lead - 1, t);
                ++downs;
            }
        }
    }

    void change(int to, int64_t t) {
        moved = to < lead ? t : 0;
        lead = to;
        since = t;
        seen.clear();
    }
};
