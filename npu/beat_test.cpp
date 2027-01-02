// clang++ -std=c++17 npu/beat_test.cpp -o t && ./t
#include <cstdio>
#include <cstdlib>
#include <map>
#include "beat.hpp"
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static constexpr int64_t R = 8333333, MS = 1000000;

struct Run { int made = 0, real = 0, late = 0, uneven = 0, same = 0; double delay = 0; };

// A game at `fps` whose stamps waver by up to `shake`; each picture is made `took` after its stamp, and SurfaceFlinger takes what it has
// `needs` before a refresh. Counted after the first three seconds.
static Run play(double fps, int64_t took, int64_t needs, int64_t shake, Beat& b, int seconds = 20) {
    Run r;
    unsigned seed = 1;
    std::map<int64_t, int> on;  // refresh: what it shows
    struct Back { int64_t at, want, done; };
    std::vector<Back> back;
    int64_t lastMade = 0;
    double delay = 0;
    const int n = int(seconds * fps);
    for (int i = 0; i < n; ++i) {
        seed = seed * 1103515245 + 12345;
        const int64_t t = 1000 * MS + int64_t(i * 1e9 / fps) + int64_t(seed >> 16) % (2 * shake + 1) - shake;
        const bool ahead = b.ahead;
        const int64_t ready = t + took, sent = ahead ? t + 6 * MS : ready;
        b.phase = (sent / R) * R;
        for (size_t k = 0; k < back.size();) {
            if (back[k].at < sent) b.seen(back[k].at, back[k].want, back[k].done), back.erase(back.begin() + long(k));
            else ++k;
        }
        const Beat::Slot s = b.next(t, sent);
        CHECK(s.real > s.made && (s.made - b.phase) % R == 0 && (s.real - s.made) % R == 0);
        if (ahead) b.made(t, ready);
        const auto lands = [&](int64_t want, int64_t have) { return std::max(want, ((have + needs + R - 1) / R) * R); };
        if (s.make) {
            const int64_t at = lands(s.made, ready);
            back.push_back({at, s.made, ahead ? ready : 0});
            if (i > 3 * fps) ++r.made, r.late += at > s.made, r.same += on.count(at) != 0, r.uneven += lastMade && std::abs(at - lastMade - int64_t(1e9 / fps)) > R * 3 / 2;
            on[at] = 1, lastMade = at;
        }
        if (s.show) {
            const int64_t at = lands(s.real, sent);
            if (i > 3 * fps) ++r.real, delay += double(at - t) / 1e6, r.same += on.count(at) != 0;
            on[at] = 2;
        }
    }
    r.delay = delay / std::max(1, r.real);
    std::printf("%.0f fps, made after %.1f ms, needs %.1f: made %d real %d late %d uneven %d same %d, real after %.1f ms, room %.1f\n", fps, double(took) / 1e6, double(needs) / 1e6, r.made, r.real, r.late, r.uneven,
                r.same, r.delay, double(b.margin) / 1e6);
    return r;
}

int main() {
    {  // a 60 fps game: every picture, no two in one refresh, and the real one within five refreshes
        Beat b;
        const Run r = play(60, 15 * MS, 7 * MS, MS / 2, b);
        CHECK(r.made >= 1015 && r.real >= 1015 && r.late == 0 && r.same == 0 && r.uneven == 0 && r.delay < 42);
    }
    {  // a slower NPU costs a refresh, not pictures
        Beat b;
        const Run r = play(60, 23 * MS, 7 * MS, MS / 2, b);
        CHECK(r.made >= 1015 && r.late == 0 && r.same == 0 && r.delay < 50);
    }
    {  // SurfaceFlinger needs more than we leave: more room is taken, and then it holds
        Beat b;
        const Run r = play(60, 15 * MS, 11 * MS, MS / 2, b, 40);
        CHECK(b.margin > Beat::LEAST && r.late < 30);
    }
    {  // where no room helps, no more and more of it is taken
        Beat b;
        play(60, 15 * MS, 40 * MS, MS / 2, b, 40);
        CHECK(b.margin == Beat::LEAST);  // and what was taken is given back
    }
    {  // 30 fps: handed over before it is made, two refreshes apart
        Beat b;
        const Run r = play(30, 20 * MS, 2 * MS, MS / 2, b);
        CHECK(b.ahead && r.made >= 500 && r.real >= 500 && r.same == 0 && r.late == 0 && r.uneven == 0 && r.delay < 52);
    }
    for (int fps : {40, 45, 50}) {  // between two refreshes: nothing lost, nothing twice
        Beat b;
        const Run r = play(fps, 15 * MS, 7 * MS, MS, b);
        CHECK(r.made >= 16 * fps && r.same < fps / 2);
    }
    {  // far too slow: left out rather than late
        Beat b;
        play(60, 15 * MS, 7 * MS, MS / 2, b, 5);
        const int64_t t = 100000 * MS;
        b.phase = t / R * R;
        b.next(t, t + 15 * MS);
        b.phase = (t + 16 * MS) / R * R;
        CHECK(!b.next(t + 16 * MS, t + 80 * MS).make);
    }
    {  // after a pause there is nothing between the two pictures, and the real one is shown alone
        Beat b;
        play(60, 15 * MS, 7 * MS, MS / 2, b, 5);
        const int64_t t = 7000 * MS;
        b.phase = t / R * R;
        const Beat::Slot s = b.next(t, t + 15 * MS);
        CHECK(!s.make && s.show && s.real < t + 60 * MS);
    }
    {  // another refresh rate: the slots lie on the new refreshes
        Beat b;
        play(60, 15 * MS, 7 * MS, MS / 2, b, 5);
        b.rate(2 * R);
        b.phase = 20000 * MS;
        const Beat::Slot s = b.next(20010 * MS, 20025 * MS);
        CHECK((s.made - b.phase) % (2 * R) == 0 && s.real - s.made == 2 * R);
    }
    std::puts("beat ok");
}
