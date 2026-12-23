// g++ -std=c++17 stale_test.cpp && ./a.out
// Engine::window() and present() against a swapchain that goes out of date, with live.cpp's frame recorded ahead.
#include "../engine/stale.hpp"
#include <cstdio>

static int bad = 0;
#define CHECK(c) do { if (!(c)) ++bad, std::printf("FAILED line %d: %s\n", __LINE__, #c); } while (0)

// A swapchain as the engine sees it: acquire and present answer OUT_OF_DATE once the window changed, until rebuilt.
struct Chain {
    Stale s;
    bool outdated = false;
    int rebuilds = 0, presents = 0, left = 0;
    void rebuild() {
        CHECK(!s.held);  // never under a held image
        s.rebuilt();
        outdated = false;
        ++rebuilds;
    }
    static constexpr int NO_IMAGE = -1;
    int window() {  // Engine::window()
        if (s.rebuildNow()) rebuild();
        for (int tries = 0; tries < 3; ++tries) {
            if (!outdated) {
                s.acquired();
                return 0;
            }
            if (!s.outOfDate()) {
                ++left;
                return NO_IMAGE;
            }
            rebuild();
        }
        return NO_IMAGE;
    }
    void present() {  // Engine::present()
        ++presents;
        if (s.presented(outdated)) rebuild();
    }
};

int main() {
    {  // nothing held: OUT_OF_DATE at acquire rebuilds at once, as before
        Chain c;
        c.outdated = true;
        CHECK(c.window() == 0);
        CHECK(c.rebuilds == 1 && c.s.held == 1 && !c.s.stale);
        c.present();
        CHECK(c.s.held == 0 && c.rebuilds == 1);
    }
    {  // OUT_OF_DATE at present: the rebuild comes right after it
        Chain c;
        c.window();
        c.outdated = true;
        c.present();
        CHECK(c.rebuilds == 1 && !c.outdated && c.s.held == 0);
    }
    {
        // live.cpp: prepare() holds an image for the next interpolated frame, then the window changes (rotation, a new
        // size). This used to end the process ("acquire out of date with 1 images held").
        Chain c;
        CHECK(c.window() == 0);  // prepare()
        const bool held = true;
        c.outdated = true;
        CHECK(c.window() == Chain::NO_IMAGE);  // show(): left out, not rebuilt under the held image
        CHECK(c.window() == Chain::NO_IMAGE);  // pair()'s first frame: left out too
        CHECK(c.rebuilds == 0 && c.s.stale && c.s.held == 1 && c.left == 2);
        // run(): held && stale -> flushHeld() presents the held image; that present rebuilds
        if (held && c.s.stale) c.present();
        CHECK(c.rebuilds == 1 && c.s.held == 0 && !c.s.stale);
        CHECK(c.window() == 0);  // frames come again
        c.present();
        CHECK(c.rebuilds == 1);
    }
    {  // the held image survives a present of another image that answered OUT_OF_DATE: still no rebuild under it
        Chain c;
        c.window();  // prepare()
        c.window();  // a frame
        c.outdated = true;
        c.present();
        CHECK(c.rebuilds == 0 && c.s.stale && c.s.held == 1);
        CHECK(c.window() == Chain::NO_IMAGE);
        c.present();  // flushHeld()
        CHECK(c.rebuilds == 1 && c.s.held == 0);
    }
    {  // pair(): its first image is acquired, the second is not; only the first goes out and the rebuild follows it
        Chain c;
        CHECK(c.window() == 0);
        c.outdated = true;
        CHECK(c.window() == Chain::NO_IMAGE);
        c.present();
        CHECK(c.rebuilds == 1 && c.s.held == 0);
    }
    {  // a window closed and opened again keeps the count of held images
        Stale s;
        s.acquired();
        s.outOfDate();
        s.rebuilt();
        CHECK(s.held == 1 && !s.rebuildNow());
        CHECK(!s.presented(false) && s.held == 0);
        CHECK(!s.presented(false) && s.held == 0);  // never below 0
    }
    if (!bad) std::printf("stale: all passed\n");
    return bad != 0;
}
