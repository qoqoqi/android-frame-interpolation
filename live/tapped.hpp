// The receiving side of the compositor tap (../root): the game's own pictures as SurfaceFlinger got them, for the engine on the
// GPU (live.cpp) and the one on the NPU (../npu/npu.cpp). Whoever includes this has now() and DIE.
#pragma once
#include "intake.hpp"
#include "../root/compose/wire.hpp"

#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <iterator>

namespace {
struct Tapped {
    // --- FG_TAP: the game's own buffers from the compositor tap (../root, AYN and Retroid devices only) instead of the mirror ---
    // The tap runs inside SurfaceFlinger and hands over each buffer of the game the moment SurfaceFlinger receives it: on
    // the Duo with Skull 23 ms before the mirror has it.
    bool tapped = false;
    int tapW = 0, tapH = 0;   // the planned size
    static constexpr int64_t TAP_SEC = 1000000000;
    int tapListen = -1, tapSock = -1;
    uint32_t tapUid = 0;
    bool tapChecked = false;  // no secure window in the app (Live.java looked); without it the tap sends nothing
    static constexpr int TAP_OTHER_SIZE = 5;  // exit code: the buffers are not of the planned size ("tell buffers WxH" says which)
    // An app can have several layers of the same size (Skull on the Duo: one per screen). The one on the main screen is
    // found by the id of the buffer SurfaceFlinger showed there (Live.java); until then the tap sends all of them.
    // While an app opens, its buffers are replaced as soon as the system bars are gone, and those from before never come again.
    // So Live.java looks several times (tapShown), and any of the last few it saw will do.
    std::atomic<uint64_t> tapBuffers[8] = {};
    std::atomic<uint32_t> tapLayer{0};
    bool tapFits = false;     // a picture of the planned size came
    // A game may make itself a new layer while we run, and its pictures do not come then. So when none has come for a while,
    // Live.java looks at what the screen shows and asks whether that is ours. A game that stands still shows one we had.
    std::atomic<int64_t> tapSeen{0};
    std::atomic<uint64_t> tapHad[tap::SLOTS] = {};
    int64_t tapOther = 0;     // before that: since when they have another size
    int64_t tapSince = 0;
    int (*bufferId)(const AHardwareBuffer*, uint64_t*) = nullptr;  // AHardwareBuffer_getId, Android 12 and later
    tap::Receiver<AHardwareBuffer*> rx;
    static bool recvBuffer(int from, AHardwareBuffer** b) { return AHardwareBuffer_recvHandleFromUnixSocket(from, b) == 0; }
    static void letGo(AHardwareBuffer* b) { AHardwareBuffer_release(b); }

    // Only SurfaceFlinger may send pictures: anything else that reached the name would be shown above the game.
    static bool fromCompositor(int s) {
        ucred who{};
        socklen_t wl = sizeof who;
        if (getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &wl) || who.uid != 1000) return false;  // AID_SYSTEM
        char label[128] = {};  // given by the kernel, and only init starts something with this one
        wl = sizeof label - 1;
        return !getsockopt(s, SOL_SOCKET, SO_PEERSEC, label, &wl) && !std::strcmp(label, "u:r:surfaceflinger:s0");
    }

    // The tap connects to us (it tries once a second) and is told which app to follow.
    bool tapListenOn(uint32_t uid, bool checked, uint64_t buffer) {
        tapUid = uid, tapChecked = checked;
        tapShown(buffer);
        if (void* nw = dlopen("libnativewindow.so", RTLD_NOW | RTLD_NOLOAD))
            bufferId = reinterpret_cast<int (*)(const AHardwareBuffer*, uint64_t*)>(dlsym(nw, "AHardwareBuffer_getId"));
        if (!bufferId) {
            std::printf("tap: no AHardwareBuffer_getId\n");
            return false;
        }
        tapListen = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::memcpy(a.sun_path + 1, tap::SOCKET, sizeof tap::SOCKET - 1);
        const socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + 1 + sizeof tap::SOCKET - 1);
        if (tapListen < 0 || bind(tapListen, reinterpret_cast<sockaddr*>(&a), len) || listen(tapListen, 2)) {
            std::printf("tap: cannot listen (%s)\n", std::strerror(errno));
            return false;
        }
        for (int k = 0; k < 30 && tapSock < 0; ++k) {
            pollfd p{tapListen, POLLIN, 0};
            poll(&p, 1, 100);
            tapAccept();
        }
        if (tapSock < 0) std::printf("tap: SurfaceFlinger did not connect (is the tap loaded?)\n");
        tapped = tapSock >= 0;
        return tapped;
    }

    void tapAccept() {
        if (tapSock >= 0) return;
        const int s = accept4(tapListen, nullptr, nullptr, SOCK_CLOEXEC);  // blocking, but see SO_RCVTIMEO
        if (s < 0) return;
        if (!fromCompositor(s)) {
            close(s);
            return;
        }
        const timeval tv{0, 100000};  // a message cut in two by a stalled sender does not hold us longer
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        if (!want(s, tapLayer ? tapLayer.load() : tap::ALL_LAYERS)) {
            close(s);
            return;
        }
        tapSock = s;
        tapSince = now();
        std::printf("tap: connected, following uid %u\n", tapUid);
        std::fflush(stdout);
    }

    // From a thread of Live.java: the main screen shows this buffer now. True once its layer is known.
    bool tapShown(uint64_t buffer) {
        bool known = !buffer;
        for (auto& b : tapBuffers) known |= b == buffer;
        if (!known) tapBuffers[tapNext++ % std::size(tapBuffers)] = buffer;
        return tapLayer != 0;
    }
    uint32_t tapNext = 0;  // tapShown only

    // These two from a thread of Live.java.
    bool tapSilent() const { return tapSeen && now() - tapSeen > TAP_SEC * 3 / 2; }
    bool tapOurs(uint64_t buffer, uint32_t layer) const {
        if (!buffer) return layer == tapLayer;
        for (const auto& b : tapHad)
            if (b == buffer) return true;
        return false;
    }

    bool wasShown(uint64_t buffer) const {
        for (const auto& b : tapBuffers)
            if (buffer && b == buffer) return true;
        return false;
    }

    bool want(int s, uint32_t layer) {
        tap::Msg w;
        w.kind = tap::WANT, w.uid = tapUid, w.frame = (tapChecked ? uint64_t(1) << 63 : 0) | layer;
        return tap::put(s, w) == tap::OK;
    }

    void tapClose() {
        close(tapSock);
        tapSock = -1;
        drop(waiting.size());
        rx.reset(letGo);  // the imported ones stay known (the GPU memory holds its own reference)
        std::printf("tap: line closed\n");
        std::fflush(stdout);
    }

    // The game's pictures that came and were not taken yet, each with a reference of ours and its fence.
    struct Waiting { AHardwareBuffer* hb; int fd; tap::Msg m; };
    std::deque<Waiting> waiting;
    Intake intake;

    static bool finished(int fd) {
        pollfd p{fd, POLLIN, 0};
        return fd < 0 || poll(&p, 1, 0) > 0;
    }
    void drop(size_t n) {
        for (; n && !waiting.empty(); --n) {
            letGo(waiting.front().hb);
            if (waiting.front().fd >= 0) close(waiting.front().fd);
            waiting.pop_front();
        }
    }

    // The next frame of the planned size, with a reference of ours and its fence (Intake::pick). Returns how many it stands
    // for: those before it are let go. Later ones that are still being drawn stay for the next call.
    // `newest`: the newest even if it is not finished, to catch up (Intake::stuck).
    int tapLatest(AHardwareBuffer** hb, int* fd, tap::Msg* m, bool newest = false) {
        tapDrain();
        if (waiting.empty()) return 0;
        const size_t k = newest ? waiting.size() - 1 : Intake::pick(waiting.size(), [&](size_t i) { return finished(waiting[i].fd); });
        return tapTake(k, hb, fd, m);
    }

    // The one at k, and those before it let go.
    int tapTake(size_t k, AHardwareBuffer** hb, int* fd, tap::Msg* m) {
        drop(k);
        *hb = waiting.front().hb, *fd = waiting.front().fd, *m = waiting.front().m;
        waiting.pop_front();
        return int(k) + 1;
    }

    // Everything that has come, into `waiting`.
    void tapDrain() {
        tapAccept();
        while (tapSock >= 0) {
            pollfd p{tapSock, POLLIN, 0};
            if (poll(&p, 1, 0) <= 0) break;
            tap::Msg x;
            int f = -1;
            if (!(p.revents & POLLIN) || !rx.next(tapSock, &x, &f, recvBuffer, letGo)) {
                tapClose();
                break;
            }
            if (!tapLayer) {  // FRAME: usage is the layer
                uint64_t id = 0;
                if (bufferId(rx.slot[x.slot], &id) == 0 && wasShown(id) && want(tapSock, uint32_t(x.usage))) {
                    tapLayer = uint32_t(x.usage);
                    std::printf("tap: the main screen shows layer %u\n", tapLayer.load());
                    std::fflush(stdout);
                } else {
                    if (f >= 0) close(f);
                    if (now() - tapSince > 3 * TAP_SEC) DIE("tap: no frame with a buffer the main screen showed came in 3 s");
                    continue;
                }
            }
            if (x.usage != tapLayer) {  // sent before the tap had our answer
                if (f >= 0) close(f);
                continue;
            }
            if (int(x.width) != tapW || int(x.height) != tapH) {  // the plan is made for one size: whoever started us makes another
                if (f >= 0) close(f);
                if (!tapFits) {  // an app that is just opening may still grow to the planned size
                    if (!tapOther) tapOther = now();
                    if (now() - tapOther < TAP_SEC) continue;
                }
                std::printf("tell buffers %ux%u\n", x.width, x.height);
                std::fflush(stdout);
                _exit(TAP_OTHER_SIZE);
            }
            tapFits = true;
            uint64_t id = 0;
            if (bufferId(rx.slot[x.slot], &id) == 0) tapHad[x.slot % tap::SLOTS] = id;
            tapSeen = now();
            AHardwareBuffer_acquire(rx.slot[x.slot]);
            waiting.push_back({rx.slot[x.slot], f, x});
        }
    }
};
}  // namespace
