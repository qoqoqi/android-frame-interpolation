// Checks pace.hpp with made-up GPU load. Build for the device or the PC and run; exit code 0 = all good.
#include "pace.hpp"
#include "even.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
constexpr int64_t R = 8333333, S = Pace::SEC;
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}

// The frame is finished `need` ns after its start; with lead L it has L * R - 10.5 ms until the deadline.
struct Sim {
    Pace p;
    int64_t t = S, step = 2 * R;
    Sim(int low = 2) { p.set(low, 3); }
    void run(double seconds, double need, double slowShare = 0, double slowNeed = 0) {
        for (const int64_t end = t + int64_t(seconds * 1e9); t < end; t += step) {
            const double ms = std::rand() % 1000 < slowShare * 1000 ? slowNeed : need;
            p.frame(t + p.lead * R, p.lead, p.lead * R - 10500000 < int64_t(ms * 1e6));
        }
    }
};
}  // namespace

int main() {
    {
        Pace p;
        p.set(1, 3);
        // Duo: a failed trial restores lead 3 while Even still holds one
        // tick. Without sharing, the real moves from capture+4 to capture+5.
        int64_t capture = S, previous = S + 4*R;
        bool steady = true;
        int trims = 0;
        for (int i = 1; i <= 240; ++i) {
            const int gap = i % 59 ? 2 : 4;
            capture += gap*R;
            p.lead = i < 30 || i > 210 ? 2 : 3;
            const int64_t span = gap == 4 ? 2*R : R;
            int64_t real = capture + (p.lead + 2)*R;
            if (p.trimHeld(gap, R, real - capture, real - span - previous, span)) {
                real -= R;
                ++trims;
            }
            steady &= real == capture + 4*R && real - span - previous == span;
            previous = real;
        }
        check(steady && trims == 181, "lead changes during repeated holds keep 2+2 and 1+1 without a fifth tick");
        p.lead = 3;
        check(!p.trimHeld(2, R, 5*R, R, R) && !p.trimHeld(2, R, 5*R, 7*R/4-1, R),
              "never trim into an occupied slot");
        check(!p.trimHeld(4, R, 3*R + 3*R/2-1, 3*R, 2*R) &&
                p.trimHeld(4, R, 3*R + 3*R/2, 3*R, 2*R),
              "a wide pair still needs 1.5 ticks from capture to mid");
        check(!p.trimHeld(2, R, 17*R/4-1, 2*R, R) &&
                p.trimHeld(2, R, 17*R/4, 2*R, R) &&
                !p.trimHeld(4, R, 19*R/4-1, 2*R, 2*R) &&
                p.trimHeld(4, R, 19*R/4, 2*R, 2*R),
              "near 4.5 ticks prefer continuity over a change in delay");
        p.set(3, 3);
        check(!p.trimHeld(2, R, 5*R, 2*R, R), "fixed lead never shares slack");
    }
    {
        Pace p;
        p.set(1, 3);
        Even e;
        for (int i = 0; i < 60; ++i) e.step(2);
        bool balanced = true;
        // stall60 skips one out of 60 source updates. The first hold
        // acquires slack. Further holds must not pump it once a second.
        for (int h = 0; h < 12; ++h) {
            const int previous = e.before;
            const auto held = e.step(4, p.isolatedHold(4, R, e.gaps));
            if (h && (4 + held.mid - previous != 2 || held.real - held.mid != 2)) balanced = false;
            for (int i = 0; i < 58; ++i) {
                const int last = e.before;
                const auto pair = e.step(2, p.isolatedHold(2, R, e.gaps));
                if (pair.mid < 0 || 2 + pair.mid - last != 1 || pair.real - pair.mid != 1) balanced = false;
            }
        }
        check(balanced, "periodic holds after the first split 2+2 and recover to 1+1");
        for (int i = 0; i < Even::CALM; ++i) e.step(2);
        check(e.before == 1 && e.late == 0, "ordinary 60 fps retires the extra tick after stalls");
        auto gaps = std::vector<int>(24, 2);
        check(p.isolatedHold(4, R, gaps) && !p.isolatedHold(4, 2*R, gaps) &&
              !p.isolatedHold(4, R, std::vector<int>(24, 4)) && !p.isolatedHold(4, R, {2, 2}),
              "only established 60 to 120 cadence qualifies for hold recovery");
        gaps[0] = 4;
        check(!p.isolatedHold(4, R, gaps), "do not treat consecutive stalls as isolated");
        p.set(2, 2);
        check(!p.isolatedHold(4, R, std::vector<int>(24, 2)), "fixed lead preserves the previous slots");
        check(Pace::canProbe(2, 1, true, 7*R/2, R) && !Pace::canProbe(2, 1, true, 7*R/2-1, R) &&
              !Pace::canProbe(2, 1, false, 4*R, R) && !Pace::canProbe(4, 0, true, 4*R, R),
              "a lead trial must leave held slack intact");
        check(Pace::caughtUp(R, R, 3*R/2, R/2) && !Pace::caughtUp(R, 2*R, 3*R/2, R/2) &&
              !Pace::caughtUp(R, R, 5*R/2, 3*R/2) && !Pace::caughtUp(R, R, R/2, 3*R/2),
              "only a regular interval with a return to on-time presentation counts as catch-up");
        p.set(1, 3);
        p.reserve(S, R, R, false);
        p.resume(2*S);
        check(!p.reserve(2*S, 3*R/2, R, false), "resume clears the old padding decision");
        p.reserve(3*S, R, R, false);
        p.rate(4*S, R, 2*R);
        check(!p.padded, "changing refresh clears the old padding decision");
    }
    { Sim s; s.run(4.5, 3); check(s.p.lead == 3, "no try before 5 s of calm"); s.run(2, 3); check(s.p.lead == 2 && s.p.downs == 1, "fast enough: goes down"); s.run(600, 3); check(s.p.downs == 1 && !s.p.ups, "and stays there"); }
    { Sim s; int low = 0; for (int k = 0; k < 36000; ++k) s.run(.1, 9), low += s.p.lead == 2; check(s.p.downs <= 12 && low <= 24, "never fast enough: at most 12 short tries in an hour"); std::printf("     tries: %d\n", s.p.downs); }
    { Sim s; s.run(9, 3, .03, 16); check(!s.p.downs, "3 % misses already at the high lead: no quick try"); s.run(600, 3, .03, 16); check(s.p.downs >= 1 && s.p.downs <= 8, "but some within 10 minutes"); std::printf("     tries: %d\n", s.p.downs); }
    { Sim s; s.run(7, 3); const int64_t a = s.t; while (s.p.lead == 2 && s.t < a + S) s.run(.01, 9); check(s.p.lead == 3 && s.t - a < S / 5, "load starts: back up within 0.2 s"); }
    { Sim s; s.run(7, 3); s.run(60, 3, .005, 9); check(s.p.ups <= 1, "rare single misses are tolerated"); }
    { Sim s; for (int k = 0; k < 60; ++k) s.run(7, 3), s.run(5, 9); check(s.p.downs <= 8, "load on and off every few seconds for 12 min: at most 8 tries"); std::printf("     tries: %d\n", s.p.downs); }
    { Sim s; for (int k = 0; k < 4; ++k) s.run(7, 3), s.run(5, 9); s.run(300, 3); check(s.p.lead == 2 && s.p.level[2].pause == Pace::WAIT, "calm again: goes down and forgets the failures"); }
    { Sim s; s.step = 4 * R; s.run(8, 3); check(s.p.lead == 2, "30 fps source works too"); }
    { Sim s; s.p.set(3, 3); s.run(60, 3); check(s.p.lead == 3, "fixed lead is left alone"); }
    { Sim s; s.run(7, 3); for (int k = 0; k < 3; ++k) s.p.frame(s.t, 3, true); check(s.p.lead == 2, "frames planned before the change do not count"); }
    { Sim s(1); s.run(12, -3); check(s.p.lead == 1 && s.p.downs == 2, "two steps down when there is time for both"); s.run(1, 9); check(s.p.lead == 3 && s.p.ups == 2, "and two steps up within 1 s when load starts"); }
    { Sim s(1); int at1 = 0; for (int k = 0; k < 36000; ++k) s.run(.1, 3), at1 += s.p.lead == 1; check(s.p.lead == 2 && s.p.ups <= 12 && at1 <= 24, "lowest step never fits: stays one above, at most 12 short tries in an hour"); std::printf("     tries: %d\n", s.p.ups); }
    { Sim s(1); s.run(12, -3); s.run(60, -3, .02, 3); check(s.p.ups >= 1, "2 % misses at the lowest step are too many"); }
    // after a pause at the same refresh rate (the overlay comes back) and after a change of the refresh rate
    { Sim s; s.run(12, 3); s.p.resume(s.t); check(s.p.lead == 2, "a pause keeps the lead that held"); s.run(1, 9); check(s.p.lead == 3, "load after it: back up within 1 s"); }
    { Sim s; s.run(5.5, 3); const bool down = s.p.lead == 2; s.p.resume(s.t); check(down && s.p.lead == 3, "a pause right after an unproven step down takes it back"); s.run(7, 3); check(s.p.lead == 2, "and it is tried again after calm"); }
    { Sim s(1); while (s.p.downs < 2) s.run(.01, -3); s.run(.3, -3); s.p.resume(s.t); s.run(.1, -3); s.p.resume(s.t); check(s.p.lead == 2, "two pauses in a row take back only one step"); }
    { Sim s(1); s.run(12, -3); s.run(.3, 9); const int up = s.p.lead; s.p.resume(s.t); check(up > 1 && s.p.lead == up, "a step up is not made bigger by a pause"); }
    { Sim s; s.run(12, 3); s.p.rate(s.t, R, 2 * R); check(s.p.lead == 3, "a new refresh rate starts at the highest lead"); s.p.rate(s.t, 2 * R, R); check(s.p.lead == 2, "back at a known rate: the lead that held there"); }
    { Sim s; s.run(5.5, 3); s.p.rate(s.t, R, 2 * R); s.p.rate(s.t, 2 * R, R); check(s.p.lead == 3, "an unproven step down is not remembered"); }
    {
        Sim s;
        while (!s.p.downs && s.t < 10 * S) s.run(.01, 3);
        check(s.p.lead == 2 && s.p.seen.empty(), "trial just started");
        s.t += 60 * S;
        Pace cached = s.p;
        cached.rate(s.t, R, 2 * R);
        cached.rate(s.t, 2 * R, R);
        check(cached.lead == 3, "idle time cannot certify a cached lead");
        s.p.resume(s.t);
        check(s.p.lead == 3, "a long pause without feedback rolls back the trial");
    }
    { Sim s; s.run(8, 3); s.t += 30 * S; s.run(3, 3); s.p.resume(s.t);
      check(s.p.lead == 3, "feedback separated by a long gap does not prove a step"); }
    { Sim s; s.run(12, 3); s.t += 60 * S; s.p.resume(s.t);
      check(s.p.lead == 2, "a proven lead survives a long pause"); }
    {
        Pace p;
        p.set(1, 3);
        check(Pace::tightPair(2*R, 2*R, R) && !Pace::tightPair(2*R, 3*R, R)
              && !Pace::tightPair(R, R, R), "protect multi-refresh pairs including phase loss");
        for (int i = 1; i <= 600; ++i) p.frame(i*S/30, p.lead, false, p.lead == 2 && i%30 != 0);
        check(p.lead == 2 && p.downs == 1, "occasional long gap cannot trigger one-tick trial");
        for (int i = 601; i <= 760; ++i) p.frame(i*S/30, p.lead, false);
        check(p.lead == 1, "fast cadence can shorten again");
        for (int i = 761; i <= 763; ++i) p.frame(i*S/30, p.lead, true, true);
        check(p.lead == 2, "tight pairs still recover from misses");
    }
    {
        Pace p;
        p.set(1, 3);
        std::vector<int> gaps(24, 2);
        gaps[0] = 3;
        check(Pace::densePair(R, R, gaps) && !Pace::densePair(2*R, R, gaps)
              && !Pace::densePair(2*R, 2*R, gaps) && !Pace::densePair(S/90, S/90, gaps),
              "only single-refresh pairs near 120 Hz qualify");
        check(!Pace::densePair(R, R, {2, 2}) && !Pace::densePair(R, R, std::vector<int>(24, 3))
              && !Pace::densePair(R, R, std::vector<int>(24, 4)), "exclude startup, 40 and 30 fps");
        // The previous lead was 3 but a phase shift left just two ticks.
        // Preserve them until a new reservation actually has a spare tick.
        for (int i = 1; i <= 120; ++i) p.frame(i*2*R, 3, false, true, true);
        check(!p.reserve(120*2*R, 3*R, R, true), "do not shorten during startup");
        const auto t = 122*2*R;
        // Clean delayed feedback alone cannot decide when the current capture
        // will land. Even past STUCK, wait for the snapped target in reserve().
        Pace feedback;
        feedback.set(1, 3);
        for (int i = 1; i <= 660; ++i) feedback.frame(i*2*R, 3, false, false, true);
        check(feedback.lead == 3 && !feedback.reserve(661*2*R, 3*R/2+R-1, R, true),
              "nominal lead and past slack cannot overrule the current budget");
        check(feedback.reserve(661*2*R, 3*R/2+R, R, true) == -1 && feedback.downs == 1,
              "one full tick may be removed exactly at the budget boundary");
        Pace missed = p, held = p;
        missed.frame(t, 3, true, false, true);
        check(!missed.reserve(t, 3*R, R, true) && !p.reserve(t+S/4, 3*R, R, true),
              "recent miss or stale feedback blocks an early trial");
        for (int i = 1; i < Pace::ENOUGH; ++i) missed.frame(t+i*2*R, 3, false, false, true);
        check(!missed.reserve(t+59*2*R, 3*R, R, true), "59 clean samples cannot hide a miss");
        missed.frame(t+60*2*R, 3, false, false, true);
        check(missed.reserve(t+60*2*R, 3*R, R, true) == -1, "60 clean samples allow recovery");
        held.frame(t, 3, false, false, false);
        check(!held.reserve(t, 3*R, R, true), "wait for regular feedback after a wider pair");
        Pace mixed = held;
        held.frame(t+2*R, 3, false, false, true);
        check(held.reserve(t+2*R, 3*R, R, true) == -1, "one isolated hold need not block every trial");
        mixed.frame(t+2*R, 3, false, false, false);
        mixed.frame(t+4*R, 3, false, false, true);
        check(!mixed.reserve(t+4*R, 3*R, R, true), "repeated stalls block a trial");
        check(!p.reserve(t, 2*R, R, true) && !p.reserve(t, 3*R, R, false) && p.lead == 3,
              "no spare tick or intentional slack: keep the existing reservation");
        check(p.reserve(t, 3*R, R, true) == -1 && p.lead == 2 && p.trial,
              "the first three-tick reservation can be shortened");
        check(!p.reserve(t, 3*R/2, R, true) && p.reserve(t, R, R, true) == 1,
              "restore only a short reservation");
        {
            // Skull on the Duo: budgets of 1.49-1.56 ticks from capture jitter. Each flip cost a two-tick gap.
            Pace a = p, b = p;
            a.padded = false;
            int flips = 0;
            for (int i = 0; i < 200; ++i) flips += a.reserve(t, i % 3 ? 3*R/2 + R/16 : 3*R/2 - R/100, R, true) != 0;
            for (int i = 0; i < 200; ++i) flips += b.reserve(t, i % 3 ? 3*R/2 + R/16 : 3*R/2 - R/100, R, true) != 1;
            check(flips == 0, "a budget jittering around 1.5 ticks keeps the last choice");
            check(!b.reserve(t, 2*R, R, true) && a.reserve(t, R, R, true) == 1, "a clear change still switches");
        }
        gaps[10] = 4;
        check(Pace::densePair(R, R, gaps), "a single four-tick hold and a three-tick gap preserve the cadence");
        gaps[15] = 4;
        check(!Pace::densePair(R, R, gaps), "repeated holds and a late gap break the cadence");
        // Duo: a 3,1 catch-up followed by a 3 in the same 24 captures.
        // Dropping protection at that point lost five successive interpolated frames.
        std::vector<int> replay(24, 2);
        replay[11] = 3;
        replay[12] = 1;
        replay[23] = 3;
        bool protectedRun = true;
        for (int i = 0; i < 5; ++i) {
            protectedRun &= Pace::densePair(R, R, replay) && (p.reserve(t, R, R, true) == 1);
            replay.erase(replay.begin());
            replay.push_back(2);
        }
        check(protectedRun, "3,1 catch-up followed by 3 keeps the phase guard");
        replay.assign(24, 2);
        std::fill_n(replay.begin(), 3, 3);
        check(!Pace::densePair(R, R, replay), "one-sided slow input stays out of quick mode");
        for (int i = 0; i < 24; ++i) replay[i] = i%2 ? 3 : 1;
        check(!Pace::densePair(R, R, replay), "an average of two ticks alone is insufficient");
        Pace fixed;
        fixed.set(2, 2);
        check(!fixed.reserve(t, R, R, true), "never move a fixed lead");
        Pace paused = p, failedTry = p;
        paused.resume(t);
        check(paused.lead == 3, "early trial is still provisional on resume");
        for (int i = 1; i <= 3; ++i) failedTry.frame(t+i*2*R, 2, true, true, true);
        for (int i = 4; i <= 300; ++i) failedTry.frame(t+i*2*R, 3, false, false, true);
        check(failedTry.lead == 3 && failedTry.ups == 1 && failedTry.downs == 1
              && !failedTry.reserve(t+300*2*R, 3*R, R, true),
              "quick trial respects recovery and retry delay");
        Pace changed = p;
        changed.rate(t, R, 2*R);
        changed.rate(t, 2*R, R);
        check(changed.lead == 3 && changed.seen.empty(), "rate changes discard a provisional quick trial");
        for (int i = 1; i <= 720; ++i)
            p.frame(t+i*2*R, p.lead, false, Pace::tightPair(R, 2*R, R, true), true);
        check(p.lead == 2 && !p.trial && p.downs == 1,
              "steady pairs cannot fall to one tick even after STUCK");
    }
    return failed != 0;
}
