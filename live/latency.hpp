#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstddef>

// Optional 60 -> 120 mode. Render the next pair as soon as possible, leaving
// enough queued work to cover isolated late captures.
struct Latency {
    static constexpr std::size_t WINDOW = 120;
    std::array<int64_t, WINDOW> stamps{};
    std::size_t next = 0, count = 0;
    int64_t last = 0, lastSkip = 0;
    int64_t irregularUntil = 0;
    double delay = 0;
    int shown = 0;
    bool active = false;
    // Entering and leaving changes the window, which shows. A game whose rate wavers would do it every few seconds: each
    // return after a short stay takes a longer steady stretch, 10 s at first, then 20, up to 2 minutes.
    int64_t since = 0, steadyFrom = 0, wait = 0;

    void leave(int64_t stamp) {
        if (active) wait = stamp - since < 60'000'000'000 && wait ? std::min<int64_t>(2*wait, 120'000'000'000) : 10'000'000'000;
        steadyFrom = stamp;
        active = false;
    }

    // Everything is measured anew, but how long to stay out is kept. After a pause (a menu) nothing speaks against coming back
    // at once: the picture was hidden, and the rate did not waver.
    void reset(int64_t stamp, bool paused = false) {
        if (paused && active) active = false, steadyFrom = stamp - wait;
        else leave(stamp);
        const Latency old = *this;
        *this = {};
        wait = old.wait, steadyFrom = old.steadyFrom;
    }

    // The next FIFO buffer had a refresh to reach the display. A gap after
    // a late submission (for example after a capture stall) is not a miss
    // for the motion search. Feedback alone cannot identify the GPU as the
    // cause; Ease also checks GPU load and whether going light helps.
    static bool missedSlot(int64_t previous, int64_t shownAt, int64_t submitted, int64_t r) {
        return previous > 0 && submitted <= previous && shownAt - previous >= 3*r/2;
    }

    void capture(int64_t stamp, int64_t r) {
        if (r < 8'160'000 || r > 8'500'000 ||
            (last && (stamp <= last || stamp - last > 12*r))) {
            reset(stamp);
            return;
        }
        if (last && stamp - last >= 7*r/2) irregularUntil = stamp + 2'000'000'000;
        last = stamp;
        stamps[next] = stamp;
        next = (next + 1) % WINDOW;
        if (count < WINDOW) ++count;
        if (count < 36) return;
        const auto oldest = stamps[count == WINDOW ? next : 0];
        const auto elapsed = stamp - oldest;
        const auto expected = int64_t(count - 1) * 2*r;
        const auto tolerance = (active ? 12 : 7) * r;
        if (elapsed + tolerance < expected || elapsed > expected + tolerance) {
            leave(stamp);
            delay = 0;
            shown = 0;
        } else if (!active && stamp - steadyFrom >= wait) {
            active = true;
            since = stamp;
        }
    }

    void presented(int64_t age, int64_t r) {
        if (!active || age < 0 || age > 12*r) return;
        const double ticks = double(age) / r;
        delay = shown ? delay + (ticks - delay)/8 : ticks;
        if (shown < 8) ++shown;
    }

    bool skip(int64_t stamp, int gap) const {
        // A late capture already drains the queue. Let the queue bridge
        // upcoming stalls when late captures recur.
        const double limit = stamp < irregularUntil ? 4.6 : 3.96;
        return active && gap == 2 && shown >= 8 && delay > limit &&
            stamp - lastSkip >= 200'000'000;
    }

    void skipped(int64_t stamp) {
        lastSkip = stamp;
        shown = 0;
    }
};
