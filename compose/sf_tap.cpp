// The tap: a small library loaded into SurfaceFlinger on a rooted device (how: ../docs/COMPOSITOR_PATH.md). It sees
// each buffer an app queues for display the moment SurfaceFlinger receives it, and passes the buffers of the game it is
// told to follow to the interpolation process. It only reads: it changes no transaction, holds no lock of
// SurfaceFlinger, never waits, and does nothing until a root process asks for an app. Nothing goes into the game.
//
// DRAFT. Not built or run yet. What still has to be written is in `ADAPTERS` below: where to hook, and how to read
// a layer's buffer and its secure flag, both differ between Android versions. Without an adapter for the running
// version the tap stays off; that is the only state it can be in today.
//
// Rules this file must keep (SurfaceFlinger going down takes the whole screen with it, and restarts the system UI):
//  - no blocking call on a binder thread: sockets are non-blocking, the lock is try_lock, a busy moment drops a frame;
//  - nothing from a layer marked secure (FLAG_SECURE) or with protected content, and nothing while that is unknown;
//  - frames go only to a peer running as root, and only for the one uid it asked for.
#ifdef __ANDROID__
#include <android/api-level.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#endif
#include "pick.hpp"
#include "wire.hpp"
#include <atomic>
#include <cstddef>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <sys/un.h>

namespace {

#ifdef __ANDROID__
#define TAP_LOG(...) __android_log_print(ANDROID_LOG_INFO, "fg_tap", __VA_ARGS__)
using Buffer = AHardwareBuffer;
#else  // lets the logic be compiled and checked on a PC
#define TAP_LOG(...) ((void)0)
struct Buffer;
#endif

// What an adapter reports for one buffer an app queued, on the binder thread that received it.
struct Seen {
    uint64_t layer = 0;      // stable for the life of the layer
    uint64_t id = 0;         // the buffer's own id (GraphicBuffer::getId), stable across frames
    Buffer* buffer = nullptr;
    int fence = -1;          // acquire fence, owned by SurfaceFlinger: dup it to keep it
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

std::mutex lock;  // only try_lock: binder threads never wait here
int sock = -1;
int64_t triedAt = -(int64_t(1) << 62);
std::atomic<uint32_t> want{0};
tap::Announcer announcer;
tap::Pick pick;

int64_t now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}

void hang_up() {
    if (sock >= 0) close(sock);
    sock = -1;
    want = 0;
    announcer.reset(), pick.reset();
}

// Connects at most once a second, and keeps the connection only if the other end runs as root: any app could have
// taken the socket's name first.
bool connected() {
    if (sock >= 0) return true;
    const int64_t t = now();
    if (t - triedAt < 1000000000) return false;
    triedAt = t;
    const int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s < 0) return false;
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path + 1, tap::SOCKET, sizeof tap::SOCKET - 1);  // abstract: sun_path[0] stays 0
    const socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + 1 + sizeof tap::SOCKET - 1);
    ucred who{};
    socklen_t wl = sizeof who;
    if (connect(s, reinterpret_cast<sockaddr*>(&a), len) || getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &wl) || who.uid != 0) {
        close(s);
        return false;
    }
    sock = s;
    TAP_LOG("connected to pid %d", int(who.pid));
    return true;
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

void seen(const Seen& s) {
    const uint32_t w = want.load(std::memory_order_relaxed);
    if (w && s.uid != w) return;  // another app than the one asked for: the common case, and the cheapest
    // with no app asked for, buffers only serve as the moment to look for a peer (at most once a second) and its requests
    std::unique_lock<std::mutex> l(lock, std::try_to_lock);
    if (!l.owns_lock() || !connected()) return;
    read_requests();
    if (!want || s.uid != want) return;
#ifdef __ANDROID__
    const bool protectedContent = s.usage & AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT;
#else
    const bool protectedContent = false;
#endif
    if (s.secure != Seen::NO || protectedContent || !s.buffer) return;
    if (!pick.frame(s.layer, s.width, s.height, now())) return;

    tap::Msg b, f;
    b.width = s.width, b.height = s.height, b.format = s.format, b.usage = s.usage, b.uid = s.uid;
    f.uid = s.uid, f.frame = s.frame, f.queued = now(), f.desired = s.desired;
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

__attribute__((constructor)) void start() {
#ifdef __ANDROID__
    const int api = android_get_device_api_level();
    for (int i = 0; i < ADAPTER_COUNT; ++i)
        if (ADAPTERS[i].api == api) {
            TAP_LOG(ADAPTERS[i].install(seen) ? "on for API %d" : "API %d: hook not in place, off", api);
            return;
        }
    TAP_LOG("no adapter for API %d: off", api);
#endif
}

}  // namespace
