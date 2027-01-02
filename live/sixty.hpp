// Shows a slower game on a fixed grid: one picture every `span` refreshes, whatever the game does. The goal is 60 fps (2 at
// 120 Hz) or 120 fps (1).
// The picture at a grid point shows the game as it was `delay` refreshes before, so that things move on by the same time from
// one picture to the next also while the game wanders between 30 and 60 fps. The delay is as short as the captures of the last
// while allowed, and it drifts instead of jumping. All in refreshes. sixty_test.cpp compares it with even.hpp.
#pragma once
#include <algorithm>
#include <cmath>

struct Sixty {
    static constexpr int MOST = 6, STILL = 8;
    static constexpr unsigned KEEP = 80;     // captures that say how long the delay has to be: the grid slides past a 40 fps game in one to two seconds
    static constexpr int HALF = 64;
    static constexpr double SNAP = .09;      // so close to a real picture (in parts of a beat) that one is shown: it is sharper
    static constexpr double BEAT = .08, ROOM = 1.2;  // how close to such a rate, in refreshes; how much delay that may cost, in such places
    static constexpr double DOWN = .02, UP = .06;  // how fast the delay changes, per refresh

    struct Shot { int at; float when; };     // refreshes after this capture; the moment between the capture before (0) and this one (1)
    int span = 2;
    unsigned spare = 0;  // so many of the last KEEP captures may come too late for their grid point: less delay
    double least = 0;    // games with a shorter beat go the ordinary way, too (refreshes)
    bool fits = true;    // a game faster than the grid is not slowed down
    // A steady game at half the grid: one picture between two real ones is the grid already, half of them real and with less
    // delay. Its clock slips past that of the screen every second or two, which would cost the real pictures here.
    int half = 0;        // captures at that rate in a row

    int n = 0;
    double beat = 0;     // mean distance of two captures
    double here = 0;     // where this capture belongs on the game's own clock, seen from when it came
    double delay = 0;    // grid point - moment shown there
    int next = 0;        // the next grid point, seen from this capture
    double lately[KEEP] = {};
    unsigned at = 0;

    // The grid for a screen of so many Hz: 120 -> 2, 60 -> 1, 144 -> 2 (72 fps), 165 -> 3 (55 fps), 90 -> 1 (90 fps).
    static int grid(double hz, double goal = 60) { return goal > 0 ? std::max(1, int(hz / goal + .4)) : 1; }

    void restart() { n = 0, beat = here = delay = 0, next = 0, at = 0, fits = true, half = 0; }

    // A new picture, `gap` refreshes after the one before. Fills `out` with the pictures between the two and returns how many;
    // -1: the grid does not apply (the start, a still screen, a faster game).
    int step(int gap, Shot (&out)[MOST]) {
        if (gap < 1 || gap > STILL) {
            restart();
            return -1;
        }
        next -= gap;
        const double was = here - gap;  // the capture before, seen from this one
        beat = n ? beat + (gap - beat) / std::min(n + 1, 12) : gap;
        // Captures come a refresh early or late; the game's own time runs more evenly than that.
        const double due = was + beat;
        here = std::max(std::clamp(due * (n < 12 ? .5 : .75), -1., 1.), was + .3);
        if (n >= 12) fits = beat > std::max(span * .9, least) * (fits ? 1 : 1.07);
        const double off = std::fabs(beat - 2 * span);
        half = off < (half < HALF ? .15 : .3) ? half + 1 : 0;
        if (!n++) {
            delay = -was, next = span;
            return -1;
        }
        while (next < 0) next += span;  // nothing had come in time for it
        // The grid point just before this capture came must have done with what was there before. The grid slides against the
        // game, so the most of the last while counts.
        lately[at++ % KEEP] = next % span - span - was;
        double most[KEEP];
        const unsigned seen = std::min(at, KEEP), leave = seen * spare / KEEP;
        std::copy(lately, lately + seen, most);
        std::nth_element(most, most + leave, most + seen, [](double a, double b) { return a > b; });
        const double need = most[leave];
        // The grid can meet every picture of the game (30 or 40 fps at 120) or every second one (40 at 60, 48 at 120). The
        // delay goes along with the slip of the two clocks to stay on them, and steps back by one such place before it gets long.
        double want = need, down = DOWN;
        const auto meets = [&](double part) { return std::fabs(beat - std::round(beat / part) * part) < BEAT; };
        const double part = n < 24 || beat < 1.25 * span ? 0 : meets(span) ? (beat > 2.5 * span ? span : 0) : meets(span / 2.) ? span / 2. : 0;
        if (part > 0) {
            const double first = next - here;
            want = first + std::ceil((need - first) / part - 1e-6) * part;
            const double near = first + std::round((delay - first) / part) * part;
            if (near >= need && near < need + part * (spare ? .2 : ROOM)) want = near;
            down = UP;
        }
        delay += std::clamp(want - delay, -down * gap, UP * gap);
        int k = 0;
        for (; k < MOST; next += span) {
            const double a = (next - delay - was) / (here - was);
            if (a > 1 + SNAP) break;
            out[k++] = {next, float(a > 1 - SNAP ? 1 : a < SNAP ? 0 : a)};
        }
        return fits && half < HALF && beat < (MOST - .5) * span ? k : -1;
    }
};
