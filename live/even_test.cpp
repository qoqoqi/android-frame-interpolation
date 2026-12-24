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
// Quantize capture times to display refreshes. At or above half the panel rate,
// a one-refresh gap needs only the real frame and a two-refresh gap has room for one mid.
bool fillsPanel(int hz, int fps, int phase) {
    Even e;
    int prev = 0, shown = 0;
    for (int k = 1; k <= 12 * fps; ++k) {
        const int t = (k * hz + phase) / fps;
        const auto s = e.step(t - prev);
        prev = t;
        if (s.real > 1 || s.real < 0) return false;
        for (int slot : {s.mid, s.real}) {
            if (slot < 0) continue;
            if (t + slot <= shown || (k > 2 * fps && t + slot != shown + 1)) return false;
            shown = t + slot;
        }
    }
    return true;
}
// 30 fps captured one tick late every period, then back on its original
// timeline. Check actual output slots, not just the number of real frames.
bool steadyPairs(int beat, int period, int phase) {
    Even e;
    int t = 0, shown = 0;
    for (int k = 0; k < 600; ++k) {
        const int i = (k + phase) % period;
        const int gap = beat + (i == 0) - (i == 1);
        t += gap;
        const auto slot = e.step(gap);
        if (k >= 60 && (slot.mid < 0 || t + slot.mid - shown != beat / 2 ||
                        slot.real - slot.mid != beat / 2 || slot.real > beat / 2 + Even::SLACK))
            return false;
        shown = t + slot.real;
    }
    // No permanent extra latency once the input settles.
    for (int k = 0; k < 3 * Even::CALM; ++k) e.step(beat);
    return e.before == beat / 2;
}
// A wall-clock 30 fps source on a 120.5 Hz display occasionally spans five
// ticks. Check the absolute midpoint between adjacent reals (twice its error
// in ticks), including the unavoidable half-tick on an odd span.
bool regular30(int beat) {
    Even e;
    int now = 0, previous = 0;
    for (int i = 1; i <= 600; ++i) {
        const int gap = beat + (beat == 4 && i % 54 == 0);
        now += gap;
        const auto s = e.step(gap);
        const int real = now + s.real, mid = now + s.mid;
        if (i > 30 && (s.mid < 0 || real - previous != gap ||
                       std::abs(2 * mid - previous - real) != gap % 2 ||
                       s.real != beat / 2 || e.held)) return false;
        previous = real;
    }
    return true;
}

bool resume30() {
    Even e;
    // Duo capture trace: stall, restart, short interval, then ordinary 30 fps.
    for (int gap : {9, 0, 2, 4}) e.step(gap);
    if (e.beat() != 4) return false;
    for (int gap : {4, 4, 5}) e.step(gap);
    int extra = 0, off = 0;
    for (int i = 0; i < 50; ++i) {
        const int previous = e.before - 4;
        const auto s = e.step(4);
        if (s.mid < 0) return false;
        extra += s.real > 2;
        off += 2 * s.mid != previous + s.real;
    }
    // Allow the two phase changes while the estimator settles, but no
    // longer than the original BACK window at the additional delay.
    return extra <= Even::BACK && off <= 2;
}
}  // namespace

int main() {
    for (int hz : {60, 90, 120, 144, 165}) {
        bool ok = true;
        for (int fps = (hz + 1) / 2; fps <= hz; ++fps)
            for (int phase : {0, fps / 2, fps - 1})
                if (!fillsPanel(hz, fps, phase)) {
                    if (ok) std::printf("first gap or excess delay at %d Hz, %d fps, phase %d\n", hz, fps, phase);
                    ok = false;
                }
        check(ok, "one output per refresh from half to full panel rate");
    }
    {
        Even e;
        bool ok = true;
        int tick = 0, shown = 1;
        double capture = 0;
        for (int fps : {60, 64, 65, 68, 70, 72, 79, 63, 60}) {
            for (int k = 0; k < fps; ++k) {
                capture += 120. / fps;
                const int next = int(std::round(capture));
                const auto s = e.step(next - tick);
                tick = next;
                if (s.mid >= 0) ok &= tick + s.mid == ++shown;
                ok &= tick + s.real == ++shown;
            }
        }
        check(ok, "variable 60-79 fps at 120 Hz: no empty or overlapping slots");
    }
    for (int beat : {2, 4}) {
        bool ok = true;
        for (int period : {2, 3, 4, 5, 6, 8, 12, 24})
            for (int phase = 0; phase < period; ++phase)
                ok &= steadyPairs(beat, period, phase);
        check(ok, beat == 2 ? "30 to 60 at 60 Hz: alternating and periodic jitter"
                            : "30 to 60 at 120 Hz: alternating and periodic jitter");
    }
    check(regular30(2) && regular30(4), "ordinary 30 fps: nearest midpoint without retaining extra delay");
    check(resume30(), "30 fps after a stall: short restart sample must not move the beat");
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
    // One picture in every refresh (`more`): what is on the screen changes each time, also when captures come late or early.
    const auto full = [](double beat, double late, double early, double& delay, double most = 4.5) {
        Even e;
        e.more = true;
        e.most = most;
        std::srand(7);
        int t = 0, shown = 0, empty = 0, all = 0;
        delay = 0;
        for (int k = 1; k <= 4000; ++k) {
            const double x = std::rand() % 10000 / 1e4, y = std::rand() % 10000 / 1e4;
            const int gap = std::max(1, int(k * beat) + (x < late) - (y < early) - t);
            t += gap;
            const Even::Slot s = e.step(gap);
            const bool fill = e.fills();
            const int first = s.mid >= 0 ? t + s.mid : t + s.real;
            if (first <= shown || s.real < 0) return 1.;
            if (s.mid >= 0 && k > 1 && t + s.from != shown) return 1.;  // the times of the pictures count from here
            if (k > 60) empty += first - shown - 1 + (s.mid >= 0 && !fill ? s.real - s.mid - 1 : 0), all += t + s.real - shown, delay += s.real / 3940.;
            shown = t + s.real;
        }
        return double(empty) / all;
    };
    double delay;
    for (const double b : {3., 4., 3.33, 3.98, 4.02}) {
        const double empty = full(b, 0, 0, delay);
        std::printf("beat %.2f: %.3f empty, delay %.2f\n", b, empty, delay);
        check(empty < .02 && delay < std::ceil(b - .03) - 1 + .3, "a picture in every refresh");
    }
    { const double empty = full(4, .15, 0, delay); std::printf("%.3f empty, delay %.2f\n", empty, delay); check(empty < .05 && delay < 4.01, "a picture in every refresh, 15 % late"); }
    { const double empty = full(5, 0, 0, delay); check(empty > .3 && delay < 2.1, "24 fps: one picture between, no more delay"); }
    for (const auto& [hz, fps] : {std::pair{144., 30.}, {144., 48.}, {165., 30.}, {165., 60.}, {90., 30.}}) {  // other screens, `most` as in live.cpp
        double d = 0;
        const double beat = hz / fps, empty = full(beat, 0, 0, d, std::min(6.5, .0375 * hz));
        std::printf("%.0f Hz, %.0f fps: %.1f %% without a new picture, delay %.2f of %.2f\n", hz, fps, 100 * empty, d, beat);
        check(empty < .01 && d < beat, "every refresh, other screens");
    }
    // Games right at the two limits: it settles for one way, also with captures a refresh early or late.
    for (const double hz : {120., 144.}) for (const double fps : {25.5, 26.4, 26.6, 26.8, 45., 47.5, 47.9, 48., 48.1, 48.5, 57.5}) for (const double off : {0., .1}) {
        Even e;
        e.more = true, e.most = std::min(6.5, .0375 * hz);
        std::srand(7);
        int t = 0, flips = 0;
        for (int k = 1; k <= 60 * fps; ++k) {
            const double x = std::rand() % 10000 / 1e4;
            const int gap = std::max(1, int(std::lround(k * hz / fps)) + (x < off) - (x > 1 - off) - t);
            t += gap;
            const bool was = e.fills();
            e.step(gap);
            flips += k > 60 && was != e.fills();
        }
        if (flips > 2) std::printf("%.0f Hz, %.1f fps, %.0f %% off: %d changes in a minute\n", hz, fps, 200 * off, flips);
        check(flips <= 2, "does not keep changing between one picture and several");
    }
    { Even a, b; b.more = true; bool ok = true; for (int k = 0; k < 500; ++k) { const int g = 2 + (k % 7 == 0) - (k % 7 == 1); const auto x = a.step(g), y = b.step(g); ok &= k < 60 || (x.mid == y.mid && x.real == y.real); } check(ok, "60 fps: nothing changes"); }
    std::printf("%d failed\n", failed);
    return failed != 0;
}
