// g++ -std=c++17 evict_test.cpp && ./a.out
#include "../engine/evict.hpp"
#include <cstdio>
#include <cstdlib>

static int bad = 0;
#define CHECK(c) do { if (!(c)) ++bad, std::printf("FAILED line %d: %s\n", __LINE__, #c); } while (0)

using K = const int*;
static int buf[64];

// The import map as Engine keeps it: buffer -> when last seen; at `max` buffers the old ones are let go before a new one.
struct Map {
    std::vector<std::pair<uint64_t, K>> seen;
    uint64_t clock = 0;
    size_t keep, max;
    int dropped = 0;
    Map(size_t k, size_t m) : keep(k), max(m) {}
    bool has(K b) const {
        for (const auto& s : seen) if (s.second == b) return true;
        return false;
    }
    void import(K b, const K (&held)[2]) {
        for (auto& s : seen) if (s.second == b) { s.first = ++clock; return; }
        if (seen.size() >= max) {
            for (K d : evict(seen, held, keep)) {
                for (size_t i = 0; i < seen.size(); ++i) if (seen[i].second == d) { seen.erase(seen.begin() + long(i)); break; }
                ++dropped;
            }
        }
        seen.push_back({++clock, b});
    }
};

int main() {
    {  // nothing to do below the limit
        const K held[2]{nullptr, nullptr};
        std::vector<std::pair<uint64_t, K>> age{{1, &buf[0]}, {2, &buf[1]}};
        CHECK(evict(age, held, 2).empty());
        CHECK(evict(age, held, 5).empty());
    }
    {  // the oldest go first, and just enough of them
        const K held[2]{nullptr, nullptr};
        std::vector<std::pair<uint64_t, K>> age{{5, &buf[5]}, {1, &buf[1]}, {3, &buf[3]}, {2, &buf[2]}, {4, &buf[4]}};
        const auto d = evict(age, held, 2);
        CHECK(d.size() == 3);
        CHECK(d.size() == 3 && d[0] == &buf[1] && d[1] == &buf[2] && d[2] == &buf[3]);
    }
    {  // a held buffer stays even if it is the oldest; the next oldest go in its place
        const K held[2]{&buf[1], &buf[3]};
        std::vector<std::pair<uint64_t, K>> age{{5, &buf[5]}, {1, &buf[1]}, {3, &buf[3]}, {2, &buf[2]}, {4, &buf[4]}, {6, &buf[6]}};
        const auto d = evict(age, held, 3);
        CHECK(d.size() == 3 && d[0] == &buf[2] && d[1] == &buf[4] && d[2] == &buf[5]);
    }
    {  // more held than may go: what is not held goes, nothing more
        const K held[2]{&buf[1], &buf[2]};
        std::vector<std::pair<uint64_t, K>> age{{1, &buf[1]}, {2, &buf[2]}, {3, &buf[3]}};
        const auto d = evict(age, held, 0);
        CHECK(d.size() == 1 && d[0] == &buf[3]);
    }
    {
        // A still screen while the system makes new buffers (it changed how it composes the screen): every capture is a
        // duplicate, goes into the older slot, and the newer slot keeps the last real frame. Engine's numbers: RING 8.
        constexpr size_t KEEP = 8 + 4, MAX = 2 * KEEP;
        Map m(KEEP, MAX);
        int cur = 0;
        K pic[2]{nullptr, nullptr};
        const auto take = [&](K b) {  // live.cpp take(): into the slot of the older frame
            m.import(b, pic);
            pic[cur ^ 1] = b;
        };
        for (int i = 0; i < 3; ++i) take(&buf[i]), cur ^= 1;  // real frames
        const K real = pic[cur];
        for (int i = 3; i < 60; ++i) take(&buf[i]);  // duplicates: cur stays
        CHECK(m.dropped > 0);
        CHECK(m.has(real));               // the frame on screen is still imported
        CHECK(m.has(pic[0]) && m.has(pic[1]));
        CHECK(m.seen.size() <= MAX);
    }
    if (!bad) std::printf("evict: all passed\n");
    return bad != 0;
}
