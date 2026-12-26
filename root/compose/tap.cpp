// libfgtap.so: the native front end for AYN and Retroid devices (design: ../DESIGN_KO.md). Ported from the Duo-only tap
// of stage 7; what changed is that no libgui build is hard-coded, see layout.hpp.
// The root launcher loads it into SurfaceFlinger with LD_PRELOAD. Being loaded before libgui, the function below takes
// the place of libgui's own; it calls the original at once and returns its result unchanged. It changes nothing it
// reads, takes no lock of SurfaceFlinger and never waits for a socket on the binder thread.
// A process of the maker's root service (ours, see peer_ok) listening on the abstract socket fg_tap asks for one app (WANT); the tap hands it that app's buffers
// of one layer as they arrive, with their acquire fences. Nothing is loaded into the game.
// Not carried over: the present time an app asks for (`desired` is always 0). Its place is known on the Duo only.
#include <android/api-level.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "layout.hpp"
#include "mailbox.hpp"
#include "pick.hpp"
#include "wire.hpp"

// ERROR: the Duo drops INFO and WARN from logcat; these are a few status lines only
#define LOG(...) __android_log_print(ANDROID_LOG_ERROR, "fgtap", __VA_ARGS__)

namespace {

constexpr const char* BD_SYM = "_ZN7android10BufferData14readFromParcelEPKNS_6ParcelE";
constexpr const char* STATUS = "/data/local/tmp/fg/status";
#ifndef FGTAP_VERSION
#define FGTAP_VERSION "dev"
#endif
constexpr int32_t UNKNOWN_ERROR = INT32_MIN;  // android::UNKNOWN_ERROR; only if libgui has no original (never expected)

using Read = int32_t (*)(void*, const void*);
std::atomic<Read> bdOrig{nullptr};
void* (*ipcSelf)() = nullptr;
uint32_t (*callingUid)(void*) = nullptr;
int api = 0;
// How the checks of layout.hpp went; the status file shows them, and the engine opens this mode only if `good` grows
std::atomic<uint32_t> good{0}, badCache{0}, badBuffer{0}, badFence{0};

int64_t now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}

Read original(std::atomic<Read>& slot, const char* sym) {
    Read r = slot.load(std::memory_order_acquire);
    if (!r) slot.store(r = reinterpret_cast<Read>(dlsym(RTLD_NEXT, sym)), std::memory_order_release);
    return r;
}

// --- forwarding ----------------------------------------------------------------------------------------------------
// An app sends each buffer once and afterwards only its cache id. So every buffer an app sends is remembered by a WEAK
// reference: that costs no memory of the buffer and does not keep it alive (SurfaceFlinger's own cache holds it while
// the app uses it); when a frame names only the cache id, the weak reference is turned into a strong one for as long
// as the tap's thread needs it, or the frame is skipped if the buffer is gone.
struct RefBase;
struct Weak;
RefBase* (*createWeak)(const void*, const void*) = nullptr;  // RefBase::createWeak (returns weakref_type*)
bool (*attemptIncStrong)(Weak*, const void*) = nullptr;
void (*decWeak)(Weak*, const void*) = nullptr;
void (*incStrong)(const void*, const void*) = nullptr;
void (*decStrong)(const void*, const void*) = nullptr;
int (*getId)(const AHardwareBuffer*, uint64_t*) = nullptr;

struct Known {
    uint32_t uid = 0;
    uint64_t cache = 0, age = 0;
    const void* buffer = nullptr;
    Weak* weak = nullptr;
};
constexpr int KNOWN = 512;  // buffers of all apps; the oldest is forgotten first
Known known_[KNOWN];
std::mutex knownLock;  // held for a few loads and stores, once per new buffer and per followed frame
uint64_t knownAge = 0;

void remember(uint32_t uid, uint64_t cache, const void* g) {
    std::lock_guard<std::mutex> l(knownLock);
    Known* x = nullptr;
    for (Known& k : known_)
        if (k.weak && k.uid == uid && k.cache == cache) x = &k;
    if (x && x->buffer == g) return void(x->age = ++knownAge);
    if (!x) {
        x = &known_[0];
        for (Known& k : known_)
            if (!k.weak || (x->weak && k.age < x->age)) x = &k;
    }
    if (x->weak) decWeak(x->weak, &known_);
    *x = {uid, cache, ++knownAge, g, reinterpret_cast<Weak*>(createWeak(g, &known_))};
}

// A strong reference on the buffer of `cache`, or null when it is unknown or gone.
const void* recall(uint32_t uid, uint64_t cache) {
    std::lock_guard<std::mutex> l(knownLock);
    for (Known& k : known_)
        if (k.weak && k.uid == uid && k.cache == cache) return attemptIncStrong(k.weak, &known_) ? k.buffer : nullptr;
    return nullptr;
}

// What the binder thread leaves for the tap's thread: a strong reference on the buffer and a copy of the fence.
struct Got {
    const void* buffer = nullptr;
    int fence = -1;
    uint32_t uid = 0, producer = 0;
    uint64_t frame = 0;
    int64_t queued = 0, desired = 0;
};
tap::Mailbox<Got, 4> box;
std::atomic<uint32_t> follow{0};  // the app asked for, 0 for none: the common case costs one compare
int bell = -1;
void let_go(Got& g) {
    if (g.buffer) decStrong(g.buffer, &box), g.buffer = nullptr;
    if (g.fence >= 0) close(g.fence), g.fence = -1;
}

// On the binder thread, after libgui has read one buffer of an app's transaction. Remembers a buffer sent along; for
// the followed app also takes a reference and a fence copy and leaves them in the box. Nothing here waits: the box
// gives up when it is busy or full, and then this frame is not forwarded.
void forward(const void* self, uint32_t uid) {
    if (uid < 10000) return;
    const layout::Fields b = layout::read(self, api);
    if (!b.cache) return;
    if (!layout::cache_ok(b.cache, uid)) return void(++badCache);
    if (b.buffer) {  // only when the app sends a buffer for the first time, so the check through the kernel is rare
        uint32_t w, h;
        if (!layout::buffer_ok(b.buffer, &w, &h)) return void(++badBuffer);
        remember(uid, b.cache, b.buffer);
        ++good;
    }
    if (uid != follow.load(std::memory_order_relaxed)) return;
    Got x;
    if (b.buffer) incStrong(b.buffer, &box), x.buffer = b.buffer;
    else x.buffer = recall(uid, b.cache);
    if (!x.buffer) return;
    int fd = -1;
    if (!layout::fence_fd(b.fence, &fd) || (fd >= 0 && ((x.fence = fcntl(fd, F_DUPFD_CLOEXEC, 0)) < 0 || !layout::is_sync(x.fence)))) {
        ++badFence;  // without its fence the frame would read as drawn
        return let_go(x);
    }
    x.uid = uid, x.queued = now(), x.producer = b.producer, x.frame = b.frame;
    if (!box.offer(std::move(x))) return let_go(x);
    eventfd_write(bell, 1);
}

}  // namespace

// libgui reads one buffer of a transaction.
extern "C" __attribute__((visibility("default"))) int32_t fgtap_bd(void* self, const void* parcel) __asm__(
    "_ZN7android10BufferData14readFromParcelEPKNS_6ParcelE");
extern "C" int32_t fgtap_bd(void* self, const void* parcel) {
    const Read o = original(bdOrig, BD_SYM);
    if (!o) return UNKNOWN_ERROR;
    const int32_t r = o(self, parcel);
    if (r == 0 && bell >= 0) {
        forward(self, callingUid(ipcSelf()));
    }
    return r;
}

namespace {

// For the engine and the PC tool. The boot id tells an old file from a tap that is not loaded any more.
void write_status() {
    static char boot[40] = {};
    static uint32_t last = ~0u;
    const uint32_t sum = good + badCache + badBuffer + badFence;
    if (sum == last) return;
    last = sum;
    if (!boot[0])
        if (const int f = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC); f >= 0) {
            if (read(f, boot, sizeof boot - 1) < 0) boot[0] = 0;
            close(f);
            boot[strcspn(boot, "\n")] = 0;
        }
    char st[240];
    const int n = std::snprintf(st, sizeof st, "version=%s api=%d forwarding=%d good=%u badCache=%u badBuffer=%u badFence=%u pid=%d boot=%s\n",
                                FGTAP_VERSION, api, bell >= 0 ? 1 : 0, good.load(), badCache.load(), badBuffer.load(), badFence.load(), getpid(), boot);
    if (const int f = open(STATUS, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); f >= 0) {
        fchmod(f, 0644);  // SurfaceFlinger runs with umask 077
        if (write(f, st, n) != n) LOG("status not written");
        close(f);
    }
}

// Everything else of forwarding runs on this thread: connecting, the requests, choosing the layer and sending.
// The peer must be one that peer_ok knows (any app could take the socket name first) and must say it checked that the app shows no
// secure window (WANT with the frame field's top bit set; the tap cannot see that flag in the app's transactions).
// Buffers with protected content are never sent.
constexpr uint64_t CHECKED = uint64_t(1) << 63;
// Root, or the shell user started through the maker's root service, as the helper of the app is (app/src/Vendor.java).
// The label comes from the kernel. An adb shell has another one and gets nothing.
bool peer_ok(int s) {
    ucred who{};
    socklen_t n = sizeof who;
    if (getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &n)) return false;
    if (who.uid == 0) return true;
    char label[128] = {};
    n = sizeof label - 1;
    return who.uid == 2000 && !getsockopt(s, SOL_SOCKET, SO_PEERSEC, label, &n) && !std::strcmp(label, "u:r:pservice:s0");
}

struct Line {
    int sock = -1;
    int64_t triedAt = -(int64_t(1) << 62);
    uint32_t layer = 0;  // asked for; 0: the largest steady layer (pick.hpp), tap::ALL_LAYERS: all
    tap::Announcer announcer;
    tap::Pick pick;
    int sent = 0;

    void hang_up() {
        if (sock >= 0) close(sock), LOG("line closed after %d frames", sent);
        sock = -1, sent = 0;
        follow = 0;
        announcer.reset(), pick.reset();
    }

    void connect_now() {
        const int64_t t = now();
        if (sock >= 0 || t - triedAt < 1000000000) return;
        triedAt = t;
        const int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (s < 0) return;
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        std::memcpy(a.sun_path + 1, tap::SOCKET, sizeof tap::SOCKET - 1);
        const socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + 1 + sizeof tap::SOCKET - 1);
        if (connect(s, reinterpret_cast<sockaddr*>(&a), len) || !peer_ok(s)) {
            close(s);
            return;
        }
        sock = s;
        LOG("line open");
    }

    void read_requests() {
        tap::Msg m;
        int fd;
        while (sock >= 0) {
            if (tap::take(sock, &m, &fd, MSG_DONTWAIT)) {
                if (fd >= 0) close(fd);
                if (m.kind != tap::WANT) continue;
                const uint32_t u = m.frame & CHECKED ? m.uid : 0;
                if (u != follow || uint32_t(m.frame) != layer) announcer.reset(), pick.reset();
                follow = u, layer = uint32_t(m.frame);
                LOG("following uid %u, layer %u", u, layer);
                continue;
            }
            if (errno != EAGAIN) hang_up();
            return;
        }
    }

    void send(const Got& g) {
        if (sock < 0 || g.uid != follow) return;
        AHardwareBuffer* h = const_cast<AHardwareBuffer*>(static_cast<const AHardwareBuffer*>(g.buffer));
        AHardwareBuffer_Desc d{};
        AHardwareBuffer_describe(h, &d);
        if (d.usage & AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT) return;
        // Android 13 names no producer; there layers of one app are told apart by their size
        const uint32_t from = g.producer ? g.producer : d.width << 16 | d.height;
        if (layer != tap::ALL_LAYERS && (layer ? from != layer : !pick.frame(from, d.width, d.height, g.queued))) return;
        uint64_t id = 0;
        if (getId(h, &id) || !id) return;
        tap::Msg b, f;
        b.width = d.width, b.height = d.height, b.format = d.format, b.usage = d.usage, b.uid = g.uid;
        f.width = d.width, f.height = d.height, f.format = d.format, f.uid = g.uid, f.frame = g.frame, f.queued = g.queued,
        f.desired = g.desired, f.usage = from;  // FRAME: usage carries the layer
        const auto send_buffer = [h](int to) {
            const int e = AHardwareBuffer_sendHandleToUnixSocket(h, to);
            return e == 0 ? tap::OK : e == -EAGAIN || e == -EWOULDBLOCK ? tap::BUSY : tap::GONE;
        };
        const tap::Sent r = announcer.frame(sock, id, b, f, g.fence, send_buffer);
        if (r == tap::GONE) hang_up();
        else if (r == tap::OK) ++sent;
    }

    [[noreturn]] void run() {
        int64_t wrote = 0;
        for (;;) {
            pollfd p[2] = {{bell, POLLIN, 0}, {sock, POLLIN, 0}};
            poll(p, sock >= 0 ? 2 : 1, sock >= 0 ? -1 : 1000);
            eventfd_t n;
            eventfd_read(bell, &n);
            if (now() - wrote > 1000000000) write_status(), wrote = now();
            connect_now();
            read_requests();
            Got g;
            while (box.take(&g)) {  // the references are let go of at once, sent or not
                send(g);
                let_go(g);
            }
        }
    }
};

__attribute__((constructor)) void start() {
    unsetenv("LD_PRELOAD");  // nothing SurfaceFlinger might start inherits the tap
    void* b = dlopen("libbinder.so", RTLD_NOW | RTLD_NOLOAD);
    if (b) {
        ipcSelf = reinterpret_cast<void* (*)()>(dlsym(b, "_ZN7android14IPCThreadState4selfEv"));
        callingUid = reinterpret_cast<uint32_t (*)(void*)>(dlsym(b, "_ZNK7android14IPCThreadState13getCallingUidEv"));
    }
    api = android_get_device_api_level();
    if (api < 33 || api > 36) return (void)LOG("API %d: no layout, off", api);
    if (!ipcSelf || !callingUid || !original(bdOrig, BD_SYM)) return (void)LOG("libbinder or libgui not as expected, off");
    void* u = dlopen("libutils.so", RTLD_NOW | RTLD_NOLOAD);
    void* nw = dlopen("libnativewindow.so", RTLD_NOW | RTLD_NOLOAD);
    if (u) {
        createWeak = reinterpret_cast<RefBase* (*)(const void*, const void*)>(dlsym(u, "_ZNK7android7RefBase10createWeakEPKv"));
        attemptIncStrong = reinterpret_cast<bool (*)(Weak*, const void*)>(dlsym(u, "_ZN7android7RefBase12weakref_type16attemptIncStrongEPKv"));
        decWeak = reinterpret_cast<void (*)(Weak*, const void*)>(dlsym(u, "_ZN7android7RefBase12weakref_type7decWeakEPKv"));
        incStrong = reinterpret_cast<void (*)(const void*, const void*)>(dlsym(u, "_ZNK7android7RefBase9incStrongEPKv"));
        decStrong = reinterpret_cast<void (*)(const void*, const void*)>(dlsym(u, "_ZNK7android7RefBase9decStrongEPKv"));
    }
    if (nw) getId = reinterpret_cast<int (*)(const AHardwareBuffer*, uint64_t*)>(dlsym(nw, "AHardwareBuffer_getId"));
    const bool canForward = createWeak && attemptIncStrong && decWeak && incStrong && decStrong && getId;
    if (canForward) {
        // the eventfd last: forward() runs only once bell is set, and by then the thread is there to empty the box
        const int b = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        pthread_t l;
        if (b >= 0 && !pthread_create(&l, nullptr, [](void*) -> void* { Line().run(); }, nullptr)) {
            pthread_detach(l);
            bell = b;
        } else if (b >= 0) {
            close(b);
        }
    }
    LOG("forwarding %s", bell >= 0 ? "ready (abstract socket fg_tap, peers of the root service only)" : "off");
}

}  // namespace
