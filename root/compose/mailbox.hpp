// Hands what a SurfaceFlinger binder thread saw to the tap's own thread (sf_tap.cpp), so that the binder thread, which
// is busy with the game's transaction, never waits: offer() takes the lock only if it is free at once, and gives up
// when it is not or the box is full. The caller then lets go of what it offered; that frame is simply not forwarded.
// take() is for the tap's thread and may wait, but only for another offer() or take() to finish copying.
#pragma once
#include <cstddef>
#include <mutex>
#include <utility>

namespace tap {

template <class T, size_t N> struct Mailbox {
    std::mutex lock;
    T items[N];
    size_t head = 0, count = 0;

    bool offer(T&& x) {
        std::unique_lock<std::mutex> l(lock, std::try_to_lock);
        if (!l.owns_lock() || count == N) return false;
        items[(head + count++) % N] = std::move(x);
        return true;
    }

    bool take(T* x) {
        std::lock_guard<std::mutex> l(lock);
        if (!count) return false;
        *x = std::move(items[head]);
        head = (head + 1) % N, --count;
        return true;
    }
};

}  // namespace tap
