// When the pictures of the NPU are shown. No Android here: beat_test.cpp.
// A game's picture comes in, one between it and the one before is made, and the made one and the real one are each given a refresh.
// The stamps are the game's own and waver; what counts is that the made picture is ready in time, and that the rhythm is kept.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

struct Beat {
    static constexpr int64_t MS = 1000000;
    static constexpr int64_t LEAST = 10100000;  // room between handing over and the refresh that holds on the Odin3
    static constexpr int64_t STEP = 400000;     // more room, when pictures come late for a while
    static constexpr int64_t MOST = LEAST + 8 * STEP;  // where that does not help, more would only cost time
    static constexpr int64_t EARLY = 3000000;   // room after the NPU is done, for a picture handed over before it is made
    static constexpr int64_t PAUSE = 100 * MS;  // further apart than that, two pictures of the game have nothing between them

    int64_t r = 8333333;  // one refresh
    int64_t phase = 0;    // when one was, 0: not known

    // Slow games (30 fps, where the two are two refreshes apart) have their picture handed over before it is made: SurfaceFlinger
    // may take it in the meantime, and waits for its fence.
    bool ahead = false;
    bool can = true;  // whether there is such a fence
    int64_t margin = LEAST, after = EARLY;

    struct Slot { int64_t made, real; bool make, show; };  // refreshes of the two, and whether each is shown

    void rate(int64_t refresh) {
        r = refresh;
        clear();
    }

    void clear() {
        phase = 0, ahead = false;
        known = false, since = calm = 0, anew = false;
        vain = 0;
        room = 31 * MS, planned = stamp = lastReal = 0;
        spent.clear(), ends.clear(), missed.clear(), over.clear(), gaps.clear();
        row = 0, offAt = 0;
    }

    // What became of a made picture. `at`: when it was seen, 0: never. `done`: when the NPU was done with it, 0: before it was handed over.
    void seen(int64_t at, int64_t want, int64_t done) {
        ++heard;
        const bool slow = !at || at > want + r / 2;
        // Not where the NPU itself was late: more room would not have helped. Handed over unfinished, it was in time with the room planned for that.
        miss(slow && (!done || want - done > (ahead ? std::min(after, 6 * MS) - MS / 2 : 6 * MS)));
        if (!ahead) return;
        if (offAt && heard - offAt > (size_t(150) << std::min(offs, 5))) offAt = 0, after = EARLY, row = 0;
        if (after >= LEAST) return;
        row = missed.back() ? row + 1 : 0;
        if (row < 3) return;
        after = LEAST, offAt = heard, ++offs;  // SurfaceFlinger does not take them unfinished just now
        missed.clear();
    }

    // A picture of the game was left out to catch up (Intake::stuck): what was planned from is a whole picture too late.
    void caughtUp() { anew = true, spent.clear(), missed.clear(); }

    // The made picture was left out, failed or too late to be shown.
    void leftOut() { miss(true); }

    // `t`: the game's stamp. Called when the made picture is ready, or with `ahead` when it is about to be made.
    Slot next(int64_t t, int64_t now) {
        if (vain) --vain, missed.clear();
        if (std::count(missed.begin(), missed.end(), true) > (ahead ? 9 : 3)) {
            calm = 0;
            // Late with all the room there is: it is not ours (the Duo's screen system draws its round corners on a GPU the game keeps
            // busy). Then the room only costs time: back to the least, and no more of it for a while.
            if (margin == MOST && (!ahead || after >= LEAST)) margin = LEAST, vain = 3600, after = ahead ? LEAST : after;
            else if (ahead && after < LEAST) after = std::min(after + 2500000, LEAST);
            else {
                margin = std::min(margin + STEP, MOST);
                if (ahead) after = std::min(after + STEP, MOST);
            }
            missed.clear();
        }
        put(spent, now - t, 120);
        if (anew && spent.size() == 20) anew = false, planned = 0;
        // Late ones before the times are known say nothing, nor do those of the first two seconds, while GPU and NPU are still waking
        // up: the room taken then would stay. And the room that one bad moment cost comes back after some quiet seconds.
        if (!known || ++since < 120) missed.clear();
        if (++calm > 600 && margin > LEAST) calm = 0, margin = std::max(LEAST, margin - STEP);
        if (spent.size() >= 20) {
            known = true;
            room = part(spent, 90) + margin;
            if (ahead) room = ends.size() >= 20 ? std::max(room, part(ends, 90) + after) : 24 * MS;
        }
        const int64_t gap = stamp ? t - stamp : 0;
        int64_t w;
        if (!phase) w = t + 3 * r;
        else {
            // The first refresh with enough room, and the rhythm of the picture before is kept as long as it has that room.
            const int64_t least = t + room, keep = planned + near(gap) * r;
            w = phase + up(least - phase) * r;
            put(over, keep - least - r, 60);
            int64_t sum = 0;
            for (int64_t z : over) sum += z;
            if (over.size() == 60 && sum > 60 * MS / 4) {  // a whole refresh of room too much for a second
                over.clear();
                w = phase + near(keep - r - phase) * r;
            } else if (planned && gap < PAUSE && keep > least - MS && keep < least + r + 2500000) w = phase + near(keep - phase) * r;
        }
        planned = w, stamp = t;
        if (gap > 0 && gap < PAUSE) put(gaps, gap, 30);
        int64_t half = r;
        if (gaps.size() >= 8) half = std::max<int64_t>(1, (part(gaps, 50, true) / 2 + r / 2) / r) * r;
        Slot s{w, w + half, w > lastReal + r / 2 && gap > 0 && gap < PAUSE, w + half > lastReal + r / 2};
        if (!ahead && now > s.real - r - r / 2 - 6 * MS) {  // it can only come after its turn: the real one is shown alone
            if (s.make) miss(true);
            s.make = false;
        }
        if (s.show) lastReal = s.real;
        if (const bool a = can && half > r; a != ahead) ahead = a, spent.clear(), ends.clear(), missed.clear();
        return s;
    }

    // With `ahead`: the picture with this stamp is made now.
    void made(int64_t t, int64_t now) { put(ends, now - t, 120); }

private:
    bool known = false, anew = false;
    int since = 0, calm = 0, row = 0, offs = 0;
    int vain = 0;  // pictures until more room is tried again
    size_t heard = 0, offAt = 0;
    int64_t room = 31 * MS, planned = 0, stamp = 0, lastReal = 0;
    std::deque<int64_t> spent, ends, over, gaps;
    std::deque<bool> missed;

    template <class T> static void put(std::deque<T>& d, T v, size_t most) {
        d.push_back(v);
        if (d.size() > most) d.pop_front();
    }
    void miss(bool m) { put(missed, m, 90); }
    static int64_t part(const std::deque<int64_t>& d, size_t percent, bool upper = false) {
        std::vector<int64_t> v(d.begin(), d.end());
        std::sort(v.begin(), v.end());
        return v[upper ? v.size() * percent / 100 : (v.size() - 1) * percent / 100];
    }
    static int64_t down(int64_t a, int64_t b) { return a / b - (a % b && (a < 0) != (b < 0)); }
    int64_t near(int64_t x) const { return down(x + r / 2, r); }
    int64_t up(int64_t x) const { return -down(-x, r); }
};
