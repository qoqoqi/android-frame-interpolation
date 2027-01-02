// Where the engine on the NPU gets its pictures: a mirror of the screen (../live/Live.java), or the game's own pictures from the compositor tap
// (../live/tapped.hpp, in the edition for AYN and Retroid only). Whoever includes this has now() and DIE.
#pragma once
#if __has_include("../live/tapped.hpp")
#include "../live/tapped.hpp"
#define FEED_TAP 1
#endif
#include "../live/intake.hpp"

#include <android/hardware_buffer.h>
#include <media/NdkImageReader.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <cstring>
#include <deque>

namespace {
struct Feed
#ifdef FEED_TAP
    : Tapped
#endif
{
#ifndef FEED_TAP
    Intake intake;
    static bool finished(int fd) {
        pollfd p{fd, POLLIN, 0};
        return fd < 0 || poll(&p, 1, 0) > 0;
    }
#endif
    // A picture, its fence (ours to close, or -1) and when it was queued. Of the mirror: `im`, which has to go back.
    struct In { AHardwareBuffer* hb = nullptr; int fd = -1; AImage* im = nullptr; uint64_t frame = 0; int64_t queued = 0; bool tall = false; };
    std::deque<In> came;  // and not taken yet
    AImageReader* reader = nullptr;  // null: the tap
    int bell = -1;
    uint64_t frames = 0;

    // The mirror, asked for at the size the NPU works at, so that the system does all the scaling.
    ANativeWindow* mirror(int w, int h) {
        // Packed for the GPU, which is what reads it (live.cpp says why this bit)
        const uint64_t use = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
        if (AImageReader_newWithUsage(w, h, AIMAGE_FORMAT_RGBA_8888, use | AHARDWAREBUFFER_USAGE_VENDOR_0, 6, &reader) != AMEDIA_OK &&
            AImageReader_newWithUsage(w, h, AIMAGE_FORMAT_RGBA_8888, use, 6, &reader) != AMEDIA_OK) DIE("image reader");
        bell = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        AImageReader_ImageListener l{this, [](void* c, AImageReader*) { eventfd_write(static_cast<Feed*>(c)->bell, 1); }};
        AImageReader_setImageListener(reader, &l);
        ANativeWindow* in = nullptr;
        AImageReader_getWindow(reader, &in);
        return in;
    }

    // Done with it, once `fence` (which goes too) is.
    static void giveBack(In& i, int fence = -1) {
        if (i.fd >= 0) close(i.fd);
        if (i.im) AImage_deleteAsync(i.im, fence);
        else {
            if (i.hb) AHardwareBuffer_release(i.hb);
            if (fence >= 0) close(fence);
        }
        i = {};
    }

    void drain() {
#ifdef FEED_TAP
        if (!reader) {
            tapDrain();
            for (; !waiting.empty(); waiting.pop_front()) {
                const Waiting& x = waiting.front();
                came.push_back({x.hb, x.fd, nullptr, x.m.frame, x.m.queued, x.m.width < x.m.height});
            }
            return;
        }
#endif
        eventfd_t rung;
        eventfd_read(bell, &rung);
        AImage* a;
        int f;
        while (a = nullptr, f = -1, AImageReader_acquireNextImageAsync(reader, &a, &f) == AMEDIA_OK) {
            In i;
            i.im = a, i.fd = f, i.frame = ++frames;
            AImage_getTimestamp(a, &i.queued);
            int32_t w = 0, h = 0;
            AImage_getWidth(a, &w), AImage_getHeight(a, &h);
            i.tall = w < h;
            if (AImage_getHardwareBuffer(a, &i.hb) != AMEDIA_OK) DIE("a mirrored picture without a buffer");
            came.push_back(i);
        }
    }

    bool there() const {
#ifdef FEED_TAP
        if (!reader) return tapSock >= 0;
#endif
        return true;
    }

    // Rings when something may have come.
    int line() const {
#ifdef FEED_TAP
        if (!reader) return tapSock >= 0 ? tapSock : tapListen;
#endif
        return bell;
    }

    // The one at k; those before it go back. Returns how many it stands for.
    int take(size_t k, In* o) {
        for (size_t i = 0; i < k; ++i) giveBack(came.front()), came.pop_front();
        *o = came.front();
        came.pop_front();
        return int(k) + 1;
    }

    // `newest`: even if it is not finished.
    int latest(In* o, bool newest) {
        drain();
        if (came.empty()) return 0;
        return take(newest ? came.size() - 1 : Intake::pick(came.size(), [&](size_t i) { return finished(came[i].fd); }), o);
    }
};
}  // namespace
