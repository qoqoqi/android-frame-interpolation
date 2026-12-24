// clang++ -std=c++17 blink_test.cpp -o blink_test && ./blink_test
// With Even and Sift: what the screen shows in every refresh, as live.cpp decides it.
#include "blink.hpp"
#include "even.hpp"
#include "sift.hpp"
#include <cstdio>
#include <string>
#include <vector>

namespace {
int failed = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failed += !ok;
}
struct Capture { int at; uint32_t diff; };  // in refreshes; cells that changed

std::string screen(const std::vector<Capture>& in, double hz, int lead, int until, bool even = true) {
    const int64_t r = int64_t(1e9 / hz);
    Even e;
    e.on = even;
    Blink b;
    Sift sift;
    std::string shown(size_t(until + 32), ' ');
    int stamp = 0;
    bool have = false;
    for (const Capture& c : in) {
        const int gap = c.at - stamp;
        Even ne = e;
        Blink nb = b;
        Even::Slot s = ne.step(gap);
        s.mid = nb.step(gap, r) && s.mid >= 0 ? s.real - 1 : -1;
        if (sift.hold(c.at * r, r, c.diff, 14400)) continue;  // nothing was shown for it: black only goes out with its real picture
        stamp = c.at, e = ne, b = nb;
        if (have && s.mid >= 0) shown[size_t(c.at + lead + s.mid)] = 'B';
        shown[size_t(c.at + lead + s.real)] = 'R';
        have = true;
    }
    char now = ' ';
    for (char& c : shown) c = now = c == ' ' ? now : c;
    return shown.substr(0, size_t(until));
}
int count(const std::string& s, const std::string& what) {
    int n = 0;
    for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + 1)) ++n;
    return n;
}
std::vector<Capture> game(int step, int from, int to) {
    std::vector<Capture> v;
    for (int t = from; t < to; t += step) v.push_back({t, 5000});
    return v;
}
}  // namespace

int main() {
    for (int lead : {1, 2, 3}) for (bool even : {true, false}) {
        const std::string at = ", lead " + std::to_string(lead) + (even ? "" : ", uneven");
        std::string s = screen(game(2, 2, 1200), 120, lead, 1200, even);
        check(count(s.substr(300), "RB") >= 448 && !count(s, "BB"), "60 fps at 120 Hz: every second refresh is black" + at);

        // paused: the game goes on drawing the same picture
        auto paused = game(2, 2, 600);
        for (int t = 600; t < 1200; t += 2) paused.push_back({t, 0});
        s = screen(paused, 120, lead, 1200, even);
        check(count(s, "B") > 100 && s.find('B', 610) == std::string::npos, "paused: the picture stays, not black" + at);

        s = screen(game(4, 4, 1200), 120, lead, 1200, even);
        check(!count(s, "B"), "30 fps: no black" + at);
        std::vector<Capture> twice;
        for (int t = 2; t < 1200; t += 2) twice.push_back({t, t % 4 ? 0u : 5000u});
        check(!count(screen(twice, 120, lead, 1200, even), "B"), "30 fps sent out at 60: no black" + at);
        check(!count(screen(game(1, 1, 1200), 120, lead, 1200, even), "B"), "120 fps: no black" + at);
        check(!count(screen(game(2, 2, 1200), 90, lead, 1200, even), "B"), "45 fps at 90 Hz: no black" + at);
        std::vector<Capture> mixed;
        for (int t = 2, k = 0; t < 1200; t += k++ % 2 ? 3 : 2) mixed.push_back({t, 5000});
        check(!count(screen(mixed, 144, lead, 1200, even), "B"), "about 60 fps at 144 Hz, which cannot be even: no black" + at);
    }
    {
        // a capture early or late, and a picture missing now and then: goes on, and black never stays for two refreshes
        std::vector<Capture> v;
        for (int t = 2, k = 0; t < 6000; t += 2, ++k) if (k % 97 != 96) v.push_back({t + (k % 23 == 5), 5000});
        const std::string s = screen(v, 120, 3, 6000);
        check(!count(s, "BB") && count(s.substr(300), "RB") > 2500, "60 fps with small trouble: goes on, black for one refresh at most");
    }
    {
        // a game that cannot hold its rate
        std::vector<Capture> v;
        for (int t = 2, k = 0; t < 6000; t += k % 5 == 4 ? 4 : 2, ++k) v.push_back({t, 5000});
        check(!count(screen(v, 120, 3, 6000), "B"), "50 fps, unsteady: no black");
    }
    {
        Blink b;
        for (int k = 0; k < 100; ++k) b.step(2, 8333333);
        const bool was = b.on;
        for (int k = 0; k < 10; ++k) b.step(4, 8333333);
        check(was && !b.on, "stops soon when the game drops to 30 fps");
        for (int k = 0; k < 50; ++k) b.step(2, 8333333);
        const bool early = b.on;
        for (int k = 0; k < 20; ++k) b.step(2, 8333333);
        check(!early && b.on, "and begins again after a steady second");
        check(!b.step(1, 16666667) && !b.on, "none at 60 Hz");
    }
    std::printf("%d failed\n", failed);
    return failed != 0;
}
