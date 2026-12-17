// clang++ -std=c++17 ease_test.cpp
#include "ease.hpp"
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>

static int failed = 0;
#define CHECK(c) do { if (!(c)) ++failed, std::printf("FAILED line %d: %s\n", __LINE__, #c); } while (0)

// Plays `seconds` at 120 Hz. `game(t, light)` gives the rate of the game, `miss(t, light)` the share of our frames that miss.
struct Run { Ease e; double light = 0, total = 0; int changes = 0; std::mt19937 g{7}; double due = 0; int64_t at = 0; double t = 0; bool rough = false; };
static void play(Run& r, double seconds, const std::function<double(double, bool)>& game, const std::function<double(double, bool)>& miss) {
    std::uniform_real_distribution<double> u(0, 1);
    for (const double end = r.t + seconds; r.t < end;) {
        double d = 1 / game(r.t, r.e.light);
        if (r.rough) d = (std::floor(d * 120) + (u(r.g) < d * 120 - std::floor(d * 120))) / 120;  // a game that waits for the screen
        r.t += d, r.due += d * 120;
        const int64_t k = int64_t(r.due + .5);
        const bool was = r.e.light;
        r.e.frame(u(r.g) < miss(r.t, was));
        r.e.picture(int64_t(r.t * 1e9), int(k - r.at));
        r.at = k;
        r.changes += was != r.e.light;
        r.total += d, r.light += was ? d : 0;
    }
}
static auto same(double x) { return [=](double, bool) { return x; }; }

int main() {
    for (double fps : {60., 30., 24., 25., 50., 40., 23.976, 59.94}) {  // all is well: never light
        Run r;
        r.e.on = true;
        play(r, 300, same(fps), same(.005));
        if (r.changes) std::printf("%.3f fps: ", fps);
        CHECK(!r.changes);
    }
    {  // our frames miss, the light search ends it: light soon, and most of the time
        Run r;
        r.e.on = true;
        play(r, 300, same(60), [](double, bool l) { return l ? .002 : .2; });
        CHECK(r.light / r.total > .85);
        CHECK(r.e.kept >= 1);
    }
    {  // they miss with both (the system's fault): few tries, fewer and fewer
        Run r;
        r.e.on = true;
        play(r, 1200, same(60), same(.12));
        CHECK(r.e.tries >= 2 && r.e.tries <= 7);
        CHECK(!r.e.kept && r.light / r.total < .07);
    }
    {  // the game cannot hold 60 and gets faster with the light search
        Run r;
        r.e.on = r.rough = true;
        play(r, 300, [](double, bool l) { return l ? 55. : 50.; }, same(0));
        CHECK(r.light / r.total > .85);
    }
    {  // it cannot hold 60, whatever we do
        Run r;
        r.e.on = r.rough = true;
        play(r, 1200, same(51), same(0));
        CHECK(r.e.tries >= 2);
        CHECK(r.light / r.total < .07);
    }
    {  // a heavy minute, then calm: normal again
        Run r;
        r.e.on = true;
        const auto heavy = [](double t, bool l) { return t > 60 && t < 120 && !l ? .2 : .001; };
        play(r, 60, same(60), heavy);
        CHECK(!r.changes);
        play(r, 60, same(60), heavy);
        CHECK(r.changes > 0);
        play(r, 120, same(60), heavy);
        CHECK(!r.e.light);
    }
    {  // a device that always loses a few, and a short hitch: light for a while at most
        Run r;
        r.e.on = true;
        play(r, 180, same(60), [](double t, bool) { return t > 20 && t < 30 ? .12 : .013; });
        CHECK(!r.e.light);
        Run s;  // only at the start: not at all
        s.e.on = true;
        play(s, 60, same(60), [](double t, bool) { return t < 3 ? .1 : .013; });
        CHECK(!s.changes);
    }
    {  // uneven, but the GPU has nothing to do (RetroArch on the Nova); then it has
        Run r;
        r.e.on = r.rough = true;
        double busy = .07;
        r.e.load = [&] { return busy; };
        play(r, 120, same(33), same(.1));
        CHECK(!r.changes);
        busy = .95;
        play(r, 60, same(33), same(.1));
        CHECK(r.e.tries >= 1);
    }
    {  // no light plan, no change; nor from loading screens
        Run r;
        play(r, 60, same(60), same(.5));
        CHECK(!r.changes);
        Run q;
        q.e.on = true;
        play(q, 300, [](double t, bool) { return int(t) % 4 ? 60. : 5.; }, same(0));
        CHECK(q.light / q.total < .1);
    }
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
