#include <cstdio>
#include <cstdlib>
#include "drain.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("drain_test: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

// A driver that holds one picture until a refresh without a new one comes. `free`: which of the two leaves it free.
struct Screen {
    bool late = true, freeReal;
    explicit Screen(bool r) : freeReal(r) {}
};

int main() {
    const int64_t R = 8333333;
    for (const bool freeReal : {false, true}) {
        Drain d;
        Screen s(freeReal);
        int64_t t = Drain::SEC * 5;
        uint32_t id = 1;
        for (int i = 0; i < 1200; ++i, t += R) {
            if (d.due(t)) {
                if (d.real == s.freeReal) s.late = false;
                d.leave(t, id);
            }
            d.shown(id++, s.late);
        }
        CHECK(!s.late && d.freed == 1 && d.left <= 2 && d.real == freeReal);
    }
    {   // it helps, but something makes it late again every two seconds: freed each time, never put off for longer
        Drain d;
        int64_t t = Drain::SEC * 5;
        uint32_t id = 1;
        bool late = false;
        int lates = 0;
        for (int i = 0; i < 120 * 60; ++i, t += R) {
            if (i % 240 == 0) late = true;
            if (d.due(t)) late = false, d.leave(t, id);
            d.shown(id++, late);
            lates += late;
        }
        CHECK(d.freed >= 29 && d.left == d.freed && lates < 120 * 60 / 6);
    }
    {   // nothing helps: tried less and less often
        Drain d;
        int64_t t = Drain::SEC * 5;
        uint32_t id = 1;
        for (int i = 0; i < 120 * 120; ++i, t += R) {
            if (d.due(t)) d.leave(t, id);
            d.shown(id++, true);
        }
        CHECK(d.freed == 0 && d.left >= 4 && d.left <= 8);
    }
    {   // on time, or late now and then: nothing is left out
        Drain d;
        for (int i = 0; i < 5000; ++i) {
            CHECK(!d.due(Drain::SEC * 5 + i * R));
            d.shown(uint32_t(i + 1), i % 20 > 2);
        }
        CHECK(d.left == 0);
    }
    {   // pictures already on their way say nothing about the try
        Drain d;
        for (uint32_t i = 1; i <= 30; ++i) d.shown(i, true);
        CHECK(d.due(Drain::SEC * 5));
        d.leave(Drain::SEC * 5, 35);
        for (uint32_t i = 31; i < 35; ++i) d.shown(i, true);
        for (uint32_t i = 35; i < 41; ++i) d.shown(i, false);
        CHECK(d.freed == 1 && !d.real);
    }
    std::printf("drain ok\n");
}
