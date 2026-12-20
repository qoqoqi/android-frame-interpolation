// Chooses how many refreshes ahead the interpolated frames are planned: fewer while that works, more when frames miss.
// Whether fewer would work is only known by trying: the deadline differs between devices, and the margin the driver
// reports (VK_GOOGLE_display_timing) varied from 0 to 14 ms in the same conditions. A try needs some calm seconds first,
// ends after a few misses, and every failed one makes the next wait longer.
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <numeric>
#include <vector>

struct Pace {
    static constexpr int64_t SEC = 1000000000;
    static constexpr int64_t PROOF = 5 * SEC, GOOD = 60 * SEC, WAIT = 10 * SEC, WAIT_MAX = 640 * SEC, STUCK = 10 * SEC;
    static constexpr int ENOUGH = 60, MISSES = 3, SLOW_MISSES = 5;  // misses that end a try: within 1 s, within PROOF

    int lo = 3, hi = 3, lead = 3;
    int ups = 0, downs = 0;

    struct Seen { int64_t t; bool miss, tight, dense; };
    std::deque<Seen> seen;
    int64_t since = 0;  // last change
    bool trial = false;  // a step down still needs feedback at this lead
    bool padded = false;  // reserve() added a tick to the last pair
    struct Level { int64_t wait = 0, pause = WAIT; } level[8];  // per lead: no try before, how long to wait after the next failure
    std::map<int64_t, int> known;  // per refresh (0.1 ms steps): the lead that held there

    void set(int low, int high) { lo = low, hi = lead = high; }

    // The refresh rate has changed: what was learned no longer holds.
    void restart() {
        padded = false;
        lead = hi;
        since = 0;
        trial = false;
        seen.clear();
        for (Level& l : level) l = {};
    }

    // The refresh rate changes at t from one refresh (ns) to another. A rate seen before starts again at the lead that held
    // there (a hot device goes from 120 to 60 Hz and back), a new one at the highest. A step down that had not proven
    // itself yet is not kept.
    void rate(int64_t /*t*/, int64_t from, int64_t to) {
        known[from / 100000] = trial ? std::min(lead + 1, hi) : lead;
        restart();
        if (const auto it = known.find(to / 100000); it != known.end()) lead = std::clamp(it->second, lo, hi);
    }

    // The overlay is back after a pause at the same refresh rate. What was learned still holds, only the window of misses
    // starts again. A step down that had not proven itself yet is taken back, to be tried again later.
    void resume(int64_t /*t*/) {
        padded = false;
        if (trial && lead < hi) ++lead;
        since = 0;
        trial = false;
        seen.clear();
    }

    // A 40 fps source can also have just one refresh from interpolated to real.
    // Require a nominal 120 Hz panel and mostly two-refresh input gaps (Even's recent history).
    static bool densePair(int64_t span, int64_t r, const std::vector<int>& gaps) {
        if (span != r || 120 * r < SEC * 98 / 100 || 120 * r > SEC * 102 / 100 || gaps.size() < 8) return false;
        // A delayed capture and its catch-up (3, 1) still take four ticks.
        // Keep protection when the next ordinary three-tick gap follows them.
        const int n = int(gaps.size());
        // One held picture per second should not disable protection for
        // the following 24 pictures. Repeated stalls still count.
        const int held = std::find(gaps.begin(), gaps.end(), 4) != gaps.end() ? 2 : 0;
        const int ticks = std::accumulate(gaps.begin(), gaps.end(), 0) - held;
        return 19*n <= 10*ticks && 10*ticks <= 21*n && std::count(gaps.begin(), gaps.end(), 2) * 4 >= 3*n;
    }

    bool isolatedHold(int gap, int64_t r, const std::vector<int>& gaps) const {
        return gap == 4 && lo != hi && densePair(r, r, gaps) &&
               std::find(gaps.begin(), gaps.end(), 4) == gaps.end();
    }

    // A presentation offset falling from 1.5 to 0.5 refreshes can cost a real
    // frame even though its successor is on time. More lead cannot fix this.
    static bool caughtUp(int64_t r, int64_t shownGap, int64_t oldOffset, int64_t offset) {
        return shownGap >= 3*r/4 && shownGap <= 5*r/4 && oldOffset > r && offset >= 0 && offset < r &&
               oldOffset - offset > r/2;
    }

    // A run of holds can keep Even's one tick of slack for several seconds.
    // Only probe a lower lead if we still have 1.5 ticks without that slack.
    static bool canProbe(int gap, int mid, bool held, int64_t budget, int64_t r) {
        return gap == 2 && (mid == 0 || (mid == 1 && held && budget >= 7*r/2));
    }

    // Even can keep a spare tick between isolated holds. A simultaneous
    // three-tick lead can then push the real frame five ticks past capture.
    // Share one tick only if the shifted mid still has its own display slot.
    // Near the boundary prefer the reservation that keeps the previous beat.
    bool trimHeld(int gap, int64_t r, int64_t realBudget, int64_t midGap, int64_t span) const {
        if (lo == hi || lead != 3 || midGap < 7*r/4 || realBudget - span - r < 3*r/2) return false;
        const bool growing = midGap + span > gap*r + r/2;
        // Match reserve's +/-0.25 tick dead band around 4.5 ticks.
        return realBudget >= (growing ? 17*r/4 : 19*r/4);
    }

    static bool tightPair(int64_t span, int64_t budget, int64_t refresh, bool dense = false) {
        // On a 120 Hz panel a single tick after capture can lose the interpolated frame.
        // Keep at least 1.5 ticks after a proposed step down, including capture phase.
        return (span >= 2 * refresh || dense) && budget - refresh < 3 * refresh / 2;
    }

    // Decide on the current snapped reservation, not the lead seen by
    // delayed feedback. The same lead can land either two or three ticks out.
    // Return a shift for BOTH pictures. Do not consume slack from Even.
    int reserve(int64_t now, int64_t budget, int64_t r, bool regular) {
        if (lo == hi) return padded = false, 0;
        // Budgets sit near whole ticks plus the capture phase, and capture stamps jitter by about
        // 0.06 ticks. With one edge at 1.5 ticks a budget of 1.5 flipped every few pairs (Skull on
        // the Duo: 3-5 two-tick gaps each time). Keep the last choice within 1.25-1.75 ticks.
        if (budget < (padded ? 7*r/4 : 5*r/4)) return padded = true, 1;
        padded = false;
        if (!regular || budget - r < 3*r/2 || lead != 3 || level[2].wait) return 0;
        // Do not speculate during startup or on stale feedback. One four-tick
        // input gap can leave a wider pair in the last second.
        if (int(seen.size()) < ENOUGH || now - since < 2*SEC) return 0;
        const auto first = seen.end() - ENOUGH;
        if (now - first->t > SEC*11/10 || !seen.back().dense) return 0;
        int wide = 0;
        for (auto it = first; it != seen.end(); ++it) {
            if (it->miss || (!it->dense && ++wide > 1)) return 0;
        }
        change(2, now);
        ++downs;
        return -1;
    }

    // One interpolated frame planned with `with`: shown at t, or never shown (t: when that became known).
    void frame(int64_t t, int with, bool miss, bool tight = false, bool dense = false) {
        if (lo == hi || with != lead) return;  // planned before the last change
        // A menu can hide the overlay for longer than PROOF. Only feedback can finish a trial.
        if (trial && (seen.empty() || t - seen.back().t > SEC)) {
            seen.clear();
            since = t;
        }
        if (!since) since = t;
        seen.push_back({t, miss, tight, dense});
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
        if (trial && t - since >= PROOF && int(seen.size()) >= ENOUGH) trial = false;
        if (lead > lo && t >= level[lead - 1].wait && int(seen.size()) >= ENOUGH) {
            if (t - since < PROOF) return;
            // reserve() owns the first dense step. A failed trial falls
            // back to the normal five-second proof and retry schedule.
            if (dense && lead == 3 && !level[2].wait) return;
            // A single longer input gap must not authorize a shorter lead for the whole stream.
            if (std::any_of(seen.begin(), seen.end(), [](const Seen& s) { return s.tight; })) return;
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
        trial = to < lead;
        lead = to;
        since = t;
        seen.clear();
    }
};
