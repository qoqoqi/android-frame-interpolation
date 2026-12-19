// clang++ -std=c++17 even_test.cpp -o even_test && ./even_test
#include "even.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}
struct Result { double off, delay, mids, swing; };  // share of real frames away from the beat, mean delay, share with an interpolated frame, share of gaps (real and interpolated frames together) that differ by 2+ refreshes from the next one

// pictures due every `beat` refreshes, late or early by one with these probabilities
Result play(Even e, double beat, double late, double early, int count = 4000) {
    std::srand(7);
    int off = 0, mids = 0, shown = 0, t = 0;
    double delay = 0;
    std::vector<int> times;
    for (int k = 1; k <= count; ++k) {
        const double x = std::rand() % 10000 / 1e4, y = std::rand() % 10000 / 1e4;
        const int a = int(k * beat) + (x < late) - (y < early), gap = std::max(1, a - t);
        t += gap;
        const Even::Slot s = e.step(gap);
        const int at = t + s.real;
        if (s.mid >= 0) {
            ++mids;
            times.push_back(t + s.mid);
            if (e.on && (t + s.mid <= shown || s.mid >= s.real)) ++failed;  // always between the two real ones; switched off there is no such promise
        }
        if (k > 60) off += std::abs(at - shown - beat) >= 1;
        if (e.on && at <= shown) ++failed;
        times.push_back(at);
        shown = at, delay += s.real;
    }
    int swings = 0;
    for (size_t k = 120; k + 2 < times.size(); ++k) swings += std::abs((times[k + 1] - times[k]) - (times[k + 2] - times[k + 1])) >= 2;
    return {double(off) / count, delay / count, double(mids) / count, double(swings) / double(times.size())};
}
}  // namespace

int main() {
    Even raw;
    raw.on = false;
    for (const double b : {2., 3., 4.}) {
        const Result r = play({}, b, 0, 0);
        check(r.off == 0 && r.delay <= int(b / 2) + .01 && r.mids > .99, "steady: on the beat, no extra delay");
    }
    for (const double b : {2., 3., 4.}) {
        const Result a = play(raw, b, .15, 0), r = play({}, b, .15, 0);
        // The real frames keep the beat, except where the interpolated frame cannot be put in the middle any other way (beat 4): one
        // real frame a refresh later instead of a row of interpolated frames 3 + 1 refreshes apart.
        check((r.off < .01 || (b == 4 && r.off < .2)) && r.swing < .01 && a.off > .15 && r.delay <= int(b / 2) + 1.01, "15 % late: on the beat with at most one refresh more, no row of short and long gaps");
    }
    { const Result r = play({}, 4, .1, .1); check(r.off < .15 && r.swing < .01, "30 fps, early and late"); }
    { const Result r = play({}, 2, .1, .1); check(r.off < .12, "60 fps, early and late: most"); }
    { const Result r = play({}, 1, 0, 0); check(r.mids == 0 && r.delay < .01, "120 fps: nothing to add"); }
    for (const double b : {1.99, 2.01, 3.98, 4.02}) { const Result r = play({}, b, 0, 0); check(r.off < .02 && r.delay < int(b / 2 + .1) + .1, "a little faster or slower than the screen: no extra delay"); }
    { const Result r = play({}, 2.26, 0, 0); check(r.mids > .99 && r.delay <= 2, "53 fps"); }
    {  // one capture a refresh late, then on time as before: the interpolated frames must not sit off the middle for a row of frames
        Even e;
        std::vector<int> at;
        int t = 0;
        auto feed = [&](int gap) { t += gap; const Even::Slot s = e.step(gap); if (s.mid >= 0) at.push_back(t + s.mid); at.push_back(t + s.real); };
        for (int k = 0; k < 60; ++k) feed(4);
        feed(5);
        for (int k = 0; k < 40; ++k) feed(4);
        int swings = 0;
        for (size_t k = 61 * 2; k + 2 < at.size(); ++k) swings += std::abs((at[k + 1] - at[k]) - (at[k + 2] - at[k + 1])) >= 2;
        check(swings <= 2, "one late capture: no row of short and long gaps");
    }
    {
        Even e;
        for (int k = 0; k < 100; ++k) e.step(2);
        e.step(3), e.step(1);
        const bool held = e.step(2).real == 2;
        for (int k = 0; k < 125; ++k) e.step(2);
        check(held && e.step(2).real == 1, "one late picture: the extra delay goes away within two seconds");
        e.step(40);
        check(e.step(4).mid >= 0 && e.before <= 3, "starts again after a still screen");
    }
    std::printf("%d failed\n", failed);
    return failed != 0;
}
