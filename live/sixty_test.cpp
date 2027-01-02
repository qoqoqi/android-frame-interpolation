// g++ -std=c++17 live/sixty_test.cpp && ./a.out: the 60 fps grid shows a picture at every grid point and moves things evenly.
#include "sixty.hpp"

#include <cstdio>
#include <functional>
#include <random>

static int failed = 0;
static void check(bool ok, const char* what) {
    if (!ok) ++failed, std::printf("FAILED: %s\n", what);
}

// std::rand() gives other numbers on every system; these are the same everywhere.
static std::minstd_rand numbers;
static double chance() { return double(numbers() - numbers.min()) / (double(numbers.max()) - numbers.min() + 1); }

struct Result { double missing, error, delay, fps; int off; double real; };

// A game whose pictures take `cost` refreshes each (it may use the time), for a minute of a screen of `hz`.
static Result play(double hz, const std::function<double(double)>& cost, double goal = 60) {
    Sixty e;
    e.span = Sixty::grid(hz, goal);
    e.least = goal > 60 ? hz / 70 : 0;
    e.spare = goal > 60 ? 2 : 0;
    double t = 0, was = 0, shown = 0, error = 0, delay = 0;
    int last = 0, lastAt = 0, n = 0, real = 0, missing = 0, off = 0, from = 0;
    while (t < 60 * hz) {
        was = t, t += cost(t / hz);
        const int at = std::max(last + 1, int(std::ceil(t - 1e-6)));
        Sixty::Shot out[Sixty::MOST];
        const int k = e.step(at - last, out);
        last = at;
        if (k < 0) off += at > 2 * hz;
        for (int i = 0; i < k; ++i) {
            const int when = at + out[i].at;
            const double moment = was + out[i].when * (t - was);
            check(out[i].at >= 0 && out[i].when >= 0 && out[i].when <= 1, "never before its capture, only between the two");
            if (lastAt) check(when > lastAt && (when - lastAt) % e.span == 0, "on the grid, one after the other");
            if (at > 2 * hz) {
                if (!from) from = when;
                real += out[i].when >= 1;
                ++n, missing += (when - lastAt) / e.span - 1, delay += (when - moment) / hz * 1000;
                const double d = (moment - shown - (when - lastAt)) / hz * 1000;
                error += d * d;
            }
            lastAt = when, shown = moment;
        }
    }
    return {double(missing) / std::max(n, 1), std::sqrt(error / std::max(n, 1)), delay / std::max(n, 1), n * hz / std::max(1, lastAt - from), off, double(real) / std::max(n, 1)};
}

int main() {
    check(Sixty::grid(120, 0) == 1, "Double has no fixed-rate grid");
    for (const double hz : {120., 60., 144., 165., 90.}) for (const double fps : {24., 30., 40., 45., 50., 55., 60.}) {
        if (hz == 90 && fps > 55) continue;
        const Result r = play(hz, [&](double) { return hz / fps; });
        std::printf("%.0f Hz, %.0f fps: %.1f shown, %.2f %% missing, moves %.2f ms off, delay %.1f ms\n", hz, fps, r.fps, 100 * r.missing, r.error, r.delay);
        if (std::fabs(hz / fps - 2 * Sixty::grid(hz)) < .1) {
            check(r.off > 1000, "half the grid: left to one picture between two");
            continue;
        }
        check(r.off == 0 && r.missing < .001, "steady game: a picture at every grid point");
        check(r.error < 2 && r.delay < 1000 / fps + 1000 / hz, "steady game: even, less than a picture and a refresh late");
    }
    for (const double hz : {120., 60.}) {
        numbers.seed(5);
        const Result r = play(hz, [&](double s) { return hz / (40 + 10 * std::sin(s * .8)) + .6 * (chance() - .5); });
        std::printf("%.0f Hz, between 30 and 50 fps: %.1f shown, %.2f %% missing, moves %.2f ms off, delay %.1f ms\n", hz, r.fps, 100 * r.missing, r.error, r.delay);
        check(r.off == 0 && r.missing < .015 && r.error < 2.5 && r.delay < 38, "a game that wanders");
    }
    for (const double goal : {60., 120.}) {   // stumbles make the delay longer, but it does not run away: the worst of many games
        double missing = 0, error = 0, delay = 0;
        for (unsigned seed = 1; seed <= 20; ++seed) {
            numbers.seed(seed * 7919);
            const Result r = play(120, [&](double) { return 120. / (chance() < .02 ? 18 : 45); }, goal);
            missing = std::max(missing, r.missing), error = std::max(error, r.error), delay = std::max(delay, r.delay);
        }
        std::printf("goal %.0f with stumbles, the worst of 20: %.2f %% missing, moves %.2f ms off, delay %.1f ms\n", goal, 100 * missing, error, delay);
        check(delay < 55 && missing < .03 && error < 2.5, "a game that stumbles");
    }
    // The clock of a 40 fps game is never quite that of the screen. A third of the pictures can be real ones, and are.
    for (const double hz : {120., 60.}) for (const double fps : {39.8, 39.97, 40.03, 40.2}) {
        const Result r = play(hz, [&](double) { return hz / fps; });
        std::printf("%.0f Hz, %.2f fps: %.0f %% real, %.2f %% missing, moves %.2f ms off, delay %.1f ms\n", hz, fps, 100 * r.real, 100 * r.missing, r.error, r.delay);
        check(r.real > .28 && r.missing < .002 && r.error < 2 && r.delay < 45, "about 40 fps: real pictures on the grid");
    }
    for (const double fps : {24., 30., 33., 40., 40.1, 45., 48., 50., 55.}) {
        const Result r = play(120, [&](double) { return 120 / fps; }, 120);
        std::printf("120 fps from %.1f: %.0f %% real, %.2f %% missing, moves %.2f ms off, delay %.1f ms\n", fps, 100 * r.real, 100 * r.missing, r.error, r.delay);
        check(r.off == 0 && r.missing < .003 && r.error < 1.5 && r.delay < 1000 / fps + 9, "a goal of 120");
        if (fps == 30 || fps == 40 || fps == 40.1) check(r.real > .95 * fps / 120, "a goal of 120: all real pictures");
    }
    {
        numbers.seed(5);
        const Result r = play(120, [&](double s) { return 120 / (40 + 10 * std::sin(s * .8)) + .6 * (chance() - .5); }, 120);
        std::printf("120 fps from 30 to 50: %.2f %% missing, moves %.2f ms off, delay %.1f ms\n", 100 * r.missing, r.error, r.delay);
        check(r.off == 0 && r.missing < .015 && r.error < 2 && r.delay < 40, "a goal of 120, a game that wanders");
    }
    check(play(120, [](double) { return 6.; }, 120).off > 500, "a goal of 120: too many pictures to make at 20 fps");
    for (const double fps : {60., 72., 90.}) check(play(120, [&](double) { return 120 / fps; }, 120).off > 60 * 50, "a goal of 120: a fast game keeps its way");
    check(play(120, [](double) { return 120 / 29.9; }).off > 1000, "half the grid, a little slower");
    check(play(120, [](double) { return 120 / 90.; }).off > 80 * 50, "a game at 90 fps is left alone");
    {   // near the limit it does not keep changing its mind
        Sixty e;
        Sixty::Shot out[Sixty::MOST];
        int flips = 0, was = 1;
        double t = 0;
        for (int k = 0, last = 0; k < 4000; ++k) {
            t += 120 / 64.;
            const int at = int(std::ceil(t)), now = e.step(at - last, out) >= 0;
            last = at;
            flips += k > 60 && now != was, was = now;
        }
        check(flips <= 2, "64 fps: does not switch to and fro");
        check(e.step(40, out) == -1 && e.step(3, out) == -1 && e.step(3, out) >= 0, "starts again after a still screen");
    }
    std::printf("%d failed\n", failed);
    return failed != 0;
}
