#include "frame_ring.h"
#include <cassert>

int main() {
    FrameRing ring;
    auto a = ring.acquire(1).value();
    auto b = ring.acquire(2).value();
    auto c = ring.acquire(3).value();
    assert(!ring.acquire(4));
    assert(!ring.consume(a, 1));
    assert(!ring.discard(a));
    assert(ring.produced(b));
    assert(!ring.consume(b, 3));
    assert(ring.consume(b, 2));
    assert(!ring.discard(b));
    assert(ring.produced(c));
    ring.reset();
    assert(!ring.acquire(1));
    assert(!ring.consume(c, 3));
    assert(ring.produced(a));
    assert(!ring.consume(a, 1));
    assert(ring.discard(a));
    auto d = ring.acquire(1).value();
    assert(d.slot == a.slot);
    assert(!ring.produced(a));
    assert(!ring.retired(d));
    assert(ring.produced(d));
    assert(!ring.discard(a));
    assert(ring.consume(d, 1));
    assert(!ring.retired(a));
    assert(!ring.acquire(5));
    assert(ring.retired(b));
    assert(!ring.retired(b));
    assert(ring.discard(c));
    assert(ring.retired(d));
}
