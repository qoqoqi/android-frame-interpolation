// Which of the game's own pictures (the tap) is taken next, and how long after queueing it we have it.
// A game that fills the GPU queues its pictures up to three ahead of the drawing. Taking the newest and waiting for it then
// costs every picture that is finished meanwhile (Odin3, 53 fps game: more than half of them).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

struct Intake {
    // The newest finished picture; while none is finished, the oldest, which will be the first. The ones before it are let go.
    template <class Done> static size_t pick(size_t n, Done done) {
        for (size_t i = n; i-- > 0;)
            if (done(i)) return i;
        return 0;
    }

    // Whether to leave out one picture to catch up. Once late, our short GPU pass stands in line behind the game's next picture,
    // so every picture from then on is a whole one late, although nothing is overloaded. Times in ns, of each picture taken: how
    // long after queueing the game had drawn it and we had it, and how far apart the game queues them. Not where the drawing
    // itself takes longer than that: there the line is the game's own. Tried more and more rarely if it does not help.
    int row = 0, since = 0, wait = 30;
    bool stuck(int64_t drawn, int64_t had, int64_t gap) {
        ++since;
        row = drawn < gap && had - drawn > gap / 2 ? row + 1 : 0;
        if (!row && since > 300) wait = 30;
        if (row < 10 || since < wait) return false;
        wait = std::min(wait * 2, 1000);
        row = since = 0;
        return true;
    }

    // What the times of the game are moved by. 0 while they are ready for us within two refreshes, as with most games.
    std::deque<int64_t> spent;
    int64_t behind = 0;

    void ready(int64_t afterQueueing, int64_t r) {
        spent.push_back(std::clamp<int64_t>(afterQueueing, 0, 200000000));
        if (spent.size() > 30) spent.pop_front();
        if (spent.size() < 10) return;
        std::vector<int64_t> v(spent.begin(), spent.end());
        std::sort(v.begin(), v.end());
        const int64_t m = v[v.size() / 2], to = m > 2 * r ? m - r : 0;
        if ((!to && m < r * 3 / 2) || (to && std::abs(to - behind) > r / 2)) behind = to;  // rarely: each change moves the rhythm once
    }

    // When picture `frame` of the game, queued at `queued`, counts as captured. A game that waits for the GPU queues its
    // pictures in fits and starts (8 to 40 ms apart at 50 fps) although they are finished evenly. So while it is behind,
    // the line through its last ones is used instead of each one's own time.
    struct Came { uint64_t frame; int64_t queued; };
    std::deque<Came> came;
    int64_t last = 0;

    int64_t stamp(uint64_t frame, int64_t queued) {
        if (!came.empty() && (frame <= came.back().frame || queued - came.back().queued > 100000000)) came.clear();
        came.push_back({frame, queued});
        if (came.size() > 48) came.pop_front();
        int64_t t = queued;
        if (behind && came.size() >= 8) {
            double x = 0, y = 0, xx = 0, xy = 0;  // least squares, counted back from this one
            for (const Came& c : came) {
                const double a = -double(frame - c.frame), b = double(c.queued - queued);
                x += a, y += b, xx += a * a, xy += a * b;
            }
            const double n = double(came.size());
            t += int64_t((y * xx - x * xy) / (n * xx - x * x));
        }
        t += behind;
        if (t <= last && last - t < 100000000) t = last + 1000000;  // never back in time
        return last = t;
    }

    void clear() { spent.clear(), came.clear(), behind = last = 0; }
};
