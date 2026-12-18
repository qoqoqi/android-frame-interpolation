// Which layer of the followed app is the game. An app may queue buffers to several layers: the game itself, and often
// a small one for its own buttons, a video or a loading animation. The tap forwards only the one picked here.
// Picked: the largest layer that got at least MIN frames within the last second. Another one takes over only when it is
// clearly larger and steady, or when the picked one has been silent for QUIET; flipping between two layers would show
// as the picture jumping between them.
#pragma once
#include <cstdint>

namespace tap {

struct Pick {
    static constexpr int64_t SEC = 1000000000, QUIET = SEC / 2;
    static constexpr int MIN = 10, STREAMS = 8;

    struct Stream {
        uint64_t id = 0;
        uint64_t area = 0;
        int64_t last = 0, since = 0;  // last frame, start of the current second
        int count = 0, rate = 0;      // frames in the current second, in the last whole one
        bool used = false;
    } s[STREAMS];
    uint64_t chosen = 0;
    bool any = false;

    void reset() { *this = Pick(); }

    // A frame of layer `id` with a buffer of w x h at t (ns). Returns whether it is to be forwarded.
    bool frame(uint64_t id, uint32_t w, uint32_t h, int64_t t) {
        Stream* x = nullptr;
        for (Stream& e : s)
            if (e.used && e.id == id) x = &e;
        if (!x) {  // a new layer replaces the one silent longest
            x = &s[0];
            for (Stream& e : s)
                if (!e.used || (x->used && e.last < x->last)) x = &e;
            if (x->used && any && x->id == chosen) any = false;
            *x = {id, 0, t, t, 0, 0, true};
        }
        x->area = uint64_t(w) * h;
        if (t - x->since >= SEC) {
            // frames per second over the window just ended, which runs from 1 to 2 seconds when frames are sparse
            x->rate = t - x->since < 2 * SEC ? int(x->count * SEC / (t - x->since)) : 0;
            x->count = 0, x->since = t;
        }
        ++x->count, x->last = t;

        const Stream* c = nullptr;
        for (const Stream& e : s)
            if (any && e.used && e.id == chosen) c = &e;
        const bool steady = x->rate >= MIN;
        if (!c || t - c->last > QUIET) {
            if (steady || !c) chosen = id, any = steady;
        } else if (id != chosen && steady && x->area * 2 > c->area * 3) {
            chosen = id;
        }
        return any && chosen == id;
    }
};

}  // namespace tap
