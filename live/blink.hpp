// BFI: when a black picture may stand between two real ones. Only in a steady game that shows each picture for two refreshes
// of a fast screen (60 fps at 120 Hz). A slower game would blink 30 times a second or less, and an unsteady one would flash,
// so there the real pictures are shown alone. It takes a while of steadiness to begin, and less trouble to stop, so that the
// brightness does not go up and down all the time. A capture that comes a refresh early or late (1 + 3) is no trouble: Even
// puts its picture back on the beat.
#pragma once
#include <cstdint>

struct Blink {
    static constexpr int WINDOW = 60;              // pictures looked back at: a second
    static constexpr int BEGIN = 1, END = 4;       // gaps that are off (4 or more refreshes): at most to begin, at least to stop
    static constexpr int64_t SLOWEST = 19500000;   // two refreshes, in ns: from about 103 Hz (51 pictures a second) on
    bool on = false;
    int gap[WINDOW] = {}, n = 0, at = 0;

    void restart() { on = false, n = at = 0; }

    // A new picture, `g` refreshes of r ns after the one before. True: black may go before it.
    bool step(int g, int64_t r) {
        if (g < 1 || g > 8 || 2 * r > SLOWEST) {  // the screen was still, or is too slow for this
            restart();
            return false;
        }
        gap[at] = g;
        at = (at + 1) % WINDOW;
        if (n < WINDOW) ++n;
        int off = 0, sum = 0;
        for (int k = 0; k < n; ++k) sum += gap[k], off += gap[k] >= 4;
        const int drift = sum > 2 * n ? sum - 2 * n : 2 * n - sum;
        if (on) on = off < END && drift < 2 * END + 2;
        else on = n == WINDOW && off <= BEGIN && drift <= 2 * BEGIN + 1;
        if (!on && off >= END) n = at = 0;  // a new second from here
        return on;
    }
};
