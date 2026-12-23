#pragma once
// When Engine rebuilds its swapchain. Kept apart from engine.hpp so that live/stale_test.cpp can run it without a device.
//
// A swapchain that went out of date can only be rebuilt once every image acquired from it is presented again. The live
// path holds one image across captures for a frame recorded ahead (live.cpp prepare()), so an acquire that answers
// OUT_OF_DATE while that image is held must not end the process: the frame is left out, the held image is presented
// next, and the rebuild follows that present.
struct Stale {
    bool stale = false;  // OUT_OF_DATE seen: rebuild once nothing is held
    int held = 0;        // images acquired and not presented yet

    bool rebuildNow() const { return stale && !held; }
    void acquired() { ++held; }
    // An acquire answered OUT_OF_DATE. True: rebuild and acquire again; false: images are held, so leave this frame out.
    bool outOfDate() {
        stale = true;
        return !held;
    }
    // An image went back with a present (whatever it answered). True: rebuild now.
    bool presented(bool outOfDate) {
        if (held > 0) --held;
        if (outOfDate) stale = true;
        return rebuildNow();
    }
    void rebuilt() { stale = false; }  // held carries over: an image of the old swapchain may still be presented
};
