// The tap: a small library loaded into SurfaceFlinger on a rooted device (how: ../docs/COMPOSITOR_PATH.md). It sees
// each buffer an app queues for display the moment SurfaceFlinger receives it, and passes the buffers of the game it is
// told to follow to the interpolation process. Nothing is loaded into the game, and nothing the game sends or gets back
// is changed, held or delayed:
//  - transactions are only read; the tap changes no state of SurfaceFlinger and takes none of its locks;
//  - on the binder thread that carries the game's transaction it does a fixed few steps (a uid compare; for the
//    followed app also a fence dup, a reference on the buffer, a try_lock and a wake-up of its own thread) and never
//    a socket call;
//  - its reference on a buffer does not keep the buffer from the game: the game gets it back when SurfaceFlinger
//    releases it from the screen, as before (to be confirmed on a device, see the design);
//  - sending, connecting and choosing the layer happen on the tap's own thread; a busy moment drops a frame for us.
// And: nothing from a layer marked secure (FLAG_SECURE) or with protected content, or while that is unknown; frames go
// only to a peer running as root, and only for the one uid it asked for.
//
// DRAFT. Not built or run yet. What still has to be written is in `ADAPTERS` below: where to hook, and how to read
// a layer's buffer and its secure flag, both differ between Android versions. Without an adapter for the running
// version the tap stays off, and no thread is started; that is the only state it can be in today.
#ifdef __ANDROID__
#include <android/api-level.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#endif
#include "mailbox.hpp"
#include "pick.hpp"
#include "wire.hpp"
#include <atomic>
#include <cstddef>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/un.h>
#include <pthread.h>

namespace {

#ifdef __ANDROID__
#define TAP_LOG(...) __android_log_print(ANDROID_LOG_INFO, "fg_tap", __VA_ARGS__)
using Buffer = AHardwareBuffer;
void keep(Buffer* b) { AHardwareBuffer_acquire(b); }
void drop(Buffer* b) { AHardwareBuffer_release(b); }
#else  // lets the logic be compiled and checked on a PC
#define TAP_LOG(...) ((void)0)
struct Buffer;
void keep(Buffer*) {}
void drop(Buffer*) {}
#endif

// What an adapter reports for one buffer an app queued, on the binder thread that received it.
struct Seen {
    uint64_t layer = 0;      // stable for the life of the layer
    uint64_t id = 0;         // the buffer's own id (GraphicBuffer::getId), stable across frames
    Buffer* buffer = nullptr;
    int fence = -1;          // acquire fence, owned by SurfaceFlinger: the tap only dups it
    uint32_t width = 0, height = 0, format = 0;
    uint64_t usage = 0;
    uint64_t frame = 0;
    int64_t desired = 0;
    uid_t uid = 0;           // the binder caller: the app that queued it
    enum { UNKNOWN, NO, YES } secure = UNKNOWN;  // the layer or one of its parents is secure
};

// One per Android version once it is written and checked on a device. `install` puts the hook in place and calls
// `seen` for every buffer; it returns false if anything it expects is missing, and must then leave no trace.
struct Adapter {
    int api;
    bool (*install)(void (*seen)(const Seen&));
};
// Candidates, from the AOSP sources, still to be confirmed with readelf on each device:
//   Android 16: TransactionState::readFromParcel in libgui (one object holds the whole transaction)
//   Android 12 to 15: layer_state_t::read in libgui, called once per layer in a transaction
// Both are exported by libgui, so an inline hook needs no symbol of SurfaceFlinger itself. The buffer may come as a
// cache id only (the app sends each buffer once); the adapter keeps the id -> buffer map from the first sighting.
// The secure flag is not in the transaction (the window manager sets it on a parent layer), so an adapter has to ask
// SurfaceFlinger's own layer state; until it can, it reports UNKNOWN and nothing is forwarded.
constexpr Adapter* ADAPTERS = nullptr;
constexpr int ADAPTER_COUNT = 0;

// What the binder thread leaves for the tap's thread: its own reference on the buffer and its own copy of the fence.
struct Got {
    Seen s;
    int64_t at = 0;
};
tap::Mailbox<Got, 4> box;
std::atomic<uint32_t> want{0};
int bell = -1;  // eventfd: the binder thread rings, the tap's thread wakes

int64_t now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}

// On the binder thread, inside the game's own transaction: as little as possible, and nothing that can wait.
void seen(const Seen& s) {
    const uint32_t w = want.load(std::memory_order_relaxed);
    if (!w || s.uid != w) return;  // no app asked for, or another one: the common case, one compare
#ifdef __ANDROID__
    const bool protectedContent = s.usage & AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT;
#else
    const bool protectedContent = false;
#endif
    if (s.secure != Seen::NO || protectedContent || !s.buffer) return;
    Got g{s, now()};
    g.s.fence = s.fence >= 0 ? fcntl(s.fence, F_DUPFD_CLOEXEC, 0) : -1;
    if (s.fence >= 0 && g.s.fence < 0) return;  // without its fence the frame would read as already drawn
    keep(g.s.buffer);
    Buffer* b = g.s.buffer;
    const int f = g.s.fence;
    if (!box.offer(std::move(g))) {  // busy or full: this frame is not forwarded
        drop(b);
        if (f >= 0) close(f);
        return;
    }
    eventfd_write(bell, 1);
}

// Everything else runs here, on a thread of the tap's own.
struct Line {
    int sock = -1;
    int64_t triedAt = -(int64_t(1) << 62);
    tap::Announcer announcer;
    tap::Pick pick;

    void hang_up() {
        if (sock >= 0) close(sock);
        sock = -1;
        want = 0;
        announcer.reset(), pick.reset();
    }

    // At most once a second, and kept only if the other end runs as root: any app could have taken the name first.
    void connect_now() {
        const int64_t t = now();
        if (sock >= 0 || t - triedAt < 1000000000) return;
        triedAt = t;
        const int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (s < 0) return;
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::memcpy(a.sun_path + 1, tap::SOCKET, sizeof tap::SOCKET - 1);  // abstract: sun_path[0] stays 0
        const socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + 1 + sizeof tap::SOCKET - 1);
        ucred who{};
        socklen_t wl = sizeof who;
        if (connect(s, reinterpret_cast<sockaddr*>(&a), len) || getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &wl) || who.uid != 0) {
            close(s);
            return;
        }
        sock = s;
        TAP_LOG("connected to pid %d", int(who.pid));
    }

    void read_requests() {
        tap::Msg m;
        int fd;
        while (sock >= 0) {
            if (tap::take(sock, &m, &fd, MSG_DONTWAIT)) {
                if (fd >= 0) close(fd);
                if (m.kind == tap::WANT && m.uid != want) want = m.uid, announcer.reset(), pick.reset();
                continue;
            }
            if (errno != EAGAIN) hang_up();
            return;
        }
    }

    void forward(const Got& g) {
        const Seen& s = g.s;
        if (sock < 0 || s.uid != want || !pick.frame(s.layer, s.width, s.height, g.at)) return;
        tap::Msg b, f;
        b.width = s.width, b.height = s.height, b.format = s.format, b.usage = s.usage, b.uid = s.uid;
        f.uid = s.uid, f.frame = s.frame, f.queued = g.at, f.desired = s.desired;
        Buffer* buffer = s.buffer;
        const auto send_buffer = [buffer](int to) {
#ifdef __ANDROID__
            const int e = AHardwareBuffer_sendHandleToUnixSocket(buffer, to);
            return e == 0 ? tap::OK : e == -EAGAIN || e == -EWOULDBLOCK ? tap::BUSY : tap::GONE;
#else
            (void)buffer, (void)to;
            return tap::GONE;
#endif
        };
        if (announcer.frame(sock, s.id, b, f, s.fence, send_buffer) == tap::GONE) hang_up();
    }

    [[noreturn]] void run() {
        for (;;) {
            pollfd p[2] = {{bell, POLLIN, 0}, {sock, POLLIN, 0}};
            poll(p, sock >= 0 ? 2 : 1, sock >= 0 ? -1 : 1000);
            eventfd_t n;
            eventfd_read(bell, &n);
            connect_now();
            read_requests();
            Got g;
            while (box.take(&g)) {  // the references are let go of at once, forwarded or not
                forward(g);
                drop(g.s.buffer);
                if (g.s.fence >= 0) close(g.s.fence);
            }
        }
    }
};

__attribute__((constructor)) void start() {
#ifdef __ANDROID__
    const int api = android_get_device_api_level();
    for (int i = 0; i < ADAPTER_COUNT; ++i)
        if (ADAPTERS[i].api == api) {
            bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
            if (bell < 0) return;
            // The hook first: until the thread connects and a WANT arrives, seen() returns at its first compare.
            // A hook that did not go in leaves no thread behind, so the interpolation never finds a tap that is off.
            if (!ADAPTERS[i].install(seen)) {
                close(bell), bell = -1;
                TAP_LOG("API %d: hook not in place, off", api);
                return;
            }
            // pthread_create, not std::thread: a failure must not throw out of a constructor in SurfaceFlinger.
            // If it fails, the hook stays in but nothing ever asks for an app, so seen() keeps returning at once.
            pthread_t t;
            if (pthread_create(&t, nullptr, [](void*) -> void* { Line().run(); }, nullptr)) {
                TAP_LOG("API %d: no thread, off", api);
                return;
            }
            pthread_detach(t);
            TAP_LOG("on for API %d", api);
            return;
        }
    TAP_LOG("no adapter for API %d: off", api);
#endif
}

}  // namespace
