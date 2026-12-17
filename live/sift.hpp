// Tells the pictures of the game or video from other changes on the screen: the system redraws small parts between two
// pictures, and an app may have an animation of its own beside its video (YouTube: 20 times a second, next to 30 fps).
// Counted as pictures those would ruin the beat. They wait for the next picture, which contains them.
// Once the pictures stop, such changes are all there is, and pass.
#pragma once
#include <algorithm>
#include <cstdint>

struct Sift {
    static constexpr int SIZES = 9, GAPS = 5;
    uint32_t size[SIZES] = {};  // how much the last pictures changed
    int gap[GAPS] = {};         // refreshes between two pictures in a row that both changed much
    int sizes = 0, gaps = 0;
    int usual = 1;              // refreshes between the last two changes that were not tiny
    bool whole = false;         // the last picture changed much
    int64_t large = 0, last = 0, beside = -(int64_t(1) << 62);  // the last change that was not tiny, the last picture, the last change held back for its size

    template <class T, int N> static T median(const T (&a)[N], int n) {
        T s[N];
        n = std::min(n, N);
        std::copy(a, a + n, s);
        std::sort(s, s + n);
        return n ? s[n / 2] : T(0);
    }
    template <class T, int N> static void add(T (&a)[N], int& n, T x) {
        a[n % N] = x;
        if (++n == 2 * N) n = N;
    }

    static int refreshes(int64_t d, int64_t r) { return int(std::min(double(d) / double(r) + .5, 1e6)); }
    int beat() const { return median(gap, gaps); }

    // Will this capture probably be held back? Asked before it was compared.
    bool likely(int64_t t, int64_t r) const { return t - beside < 1000000000 && refreshes(t - last, r) < beat(); }

    // A capture of time t in which `diff` of `cells` differ from the last picture, with refreshes of r. True: no picture.
    bool hold(int64_t t, int64_t r, uint32_t diff, uint32_t cells) {
        if (!diff) return true;
        const bool tiny = diff < cells / 500, part = diff < median(size, sizes) / 2;
        if (tiny && refreshes(t - large, r) * 2 <= usual * 3) return true;
        const int since = refreshes(t - last, r);
        if (part && since < beat()) {
            beside = t;
            return true;
        }
        if (!tiny) {
            usual = std::min(refreshes(t - large, r), 8);
            large = t;
        }
        if (!part && whole && since <= 8) add(gap, gaps, since);
        add(size, sizes, diff);
        whole = !part;
        last = t;
        return false;
    }
};
