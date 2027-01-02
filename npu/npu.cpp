// The interpolation on the NPU, with a mirror of the screen or the game's own pictures (feed.hpp) and our own layer above the game. Loaded by ../live/Live.java in
// place of liblive.so, with the same functions, where Live found that it fits (Npu.unfit). docs/NPU.md says how it works and what it cannot do.
//
// game's buffer or mirror -> GPU: made plain (and small) -> DSP: the picture between it and the one before -> SurfaceFlinger, each at its refresh
//
// Whatever goes wrong ends this process with a code of its own, our layer first: the game is seen at once, and the broker goes on with
// the engine on the GPU (../live/java/Npu.java).
#define FG_TAG "fgnpu"
#include <android/log.h>
#include <time.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#define DIE(...) (std::printf(__VA_ARGS__), std::puts(""), std::fflush(stdout), __android_log_assert(nullptr, FG_TAG, __VA_ARGS__))
#define VK(x) do { const VkResult r_ = (x); if (r_ != VK_SUCCESS) DIE("%s -> %d", #x, int(r_)); } while (0)

namespace {
int64_t now() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}
}  // namespace

#include "dsp.hpp"
#include "plain.hpp"
#include "beat.hpp"
#include "feed.hpp"
#include "../live/rest.hpp"
#include "../live/sift.hpp"

#include <android/choreographer.h>
#include <android/looper.h>
#include <android/native_window_jni.h>
#include <android/surface_control.h>
#include <android/surface_control_jni.h>
#include <fcntl.h>
#include <signal.h>
#include <jni.h>
#include <linux/dma-buf.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>

#include <condition_variable>
#include <mutex>
#include <thread>

namespace {
int W = 1920, H = 1080;  // what the NPU works at, whatever the size of the pictures: or 1280x960 (Npu.java decides). A picture that stands upright is laid down for it
int across() { return (H + 63) & ~63; }  // pixels from row to row of a picture that stands upright
enum Exit { TRY_FAILED = 20, NO_ANSWER = 21, FAILS = 22, TOO_SLOW = 23, NEVER = 24 };  // all of 20 to 29 mean: not with the NPU (Tap.java)

// A fence the CPU signals, when the NPU is done: a timeline of the GPU driver (its public interface, linux/msm_kgsl.h; no root).
class Timeline {
    struct Create { uint64_t seq; uint32_t id, pad; };
    struct Value { uint64_t seq; uint32_t id, pad; };
    struct Signal { uint64_t list; uint32_t count, size; };
    struct Fence { uint64_t seq; uint32_t id; int fd; };
    int dev = -1;
    uint32_t id = 0;

public:
    bool open() {
        dev = ::open("/dev/kgsl-3d0", O_RDWR | O_CLOEXEC);
        Create c{};
        if (dev < 0 || ioctl(dev, _IOWR(9, 0x58, Create), &c)) return std::printf("timeline: %s\n", strerror(errno)), false;
        id = c.id;
        return true;
    }
    int fence(uint64_t v) {
        Fence f{v, id, -1};
        if (ioctl(dev, _IOWR(9, 0x5C, Fence), &f)) DIE("timeline fence: %s", strerror(errno));
        return f.fd;
    }
    void signal(uint64_t v) {
        Value x{v, id, 0};
        Signal s{reinterpret_cast<uintptr_t>(&x), 1, sizeof x};
        if (ioctl(dev, _IOW(9, 0x5B, Signal), &s)) DIE("timeline signal: %s", strerror(errno));
    }
};

struct Picture { AHardwareBuffer* b = nullptr; Map m; uint64_t serial = 0; int way = 1; };

struct Npu : Feed {
    std::string dir;
    Dsp dsp;
    Plain gpus[2];  // in turn: the copy of one picture can wait for the game while that of the one before is used
    Timeline timeline;
    Beat beat;
    Rest rest;
    Sift sift;     // the mirror only: it also brings changes that are no pictures of the game
    ASurfaceControl* layer = nullptr;
    std::function<void(bool, bool)> layers;  // Live.layers: our layer, the mirror
    std::atomic<int64_t> refreshNow{0};
    std::atomic<int> turn{1};  // how the panel stands under the picture: 1 or 2 (dsp/share.h), 3: the screen stands upright as the panel does
    static int pixels(int way) { return way == 3 ? 1 : way; }  // the picture is then laid down, and stood up again the same way
    int planW = 0, planH = 0;  // what our layer is measured in
    bool trace = std::getenv("FG_TRACE") != nullptr, noRest = std::getenv("FG_NOREST") != nullptr;

    static constexpr int OURS = 8, MADE = 6;
    Picture plain[OURS], small[OURS], screen[OURS], made[MADE];  // the last two stand upright, as the panel does

    // --- memory ---
    static Map map(AHardwareBuffer* b) {
        struct Handle { int version, fds, ints, data[]; };
        static const auto handle = reinterpret_cast<const Handle* (*)(const AHardwareBuffer*)>(dlsym(dlopen("libnativewindow.so", RTLD_NOW), "AHardwareBuffer_getNativeHandle"));
        if (!handle) DIE("no native handle");
        AHardwareBuffer_Desc d;
        AHardwareBuffer_describe(b, &d);
        Map m;
        m.fd = handle(b)->data[0], m.stride = d.stride, m.size = size_t(lseek(m.fd, 0, SEEK_END));
        void* p = mmap(nullptr, m.size, PROT_READ | PROT_WRITE, MAP_SHARED, m.fd, 0);
        if (p == MAP_FAILED) DIE("cannot map a picture");
        m.p = static_cast<uint8_t*>(p);
        return m;
    }

    static void allocate(Picture& p, uint32_t w, uint32_t h, uint64_t use) {
        const AHardwareBuffer_Desc q{w, h, 1, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, use | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, 0, 0, 0};
        if (AHardwareBuffer_allocate(&q, &p.b)) DIE("no memory for pictures");
        p.m = map(p.b);
        if (p.m.stride != (w == uint32_t(H) ? uint32_t(across()) : w)) DIE("rows of %u pixels for %u", p.m.stride, w);  // the DSP reads rows without a gap
    }

    static void sync(const Map& m, uint64_t flags) {
        dma_buf_sync s{flags};
        ioctl(m.fd, DMA_BUF_IOCTL_SYNC, &s);
    }

    void open(ASurfaceControl* parent, ANativeWindow* window, int across, int down) {
        W = across, H = down;
        if (!dsp.open(dir, H)) quit(dsp.never ? NEVER : TRY_FAILED, "no NPU");
        for (Plain& g : gpus) g.open(uint32_t(W), uint32_t(H), [this](const char* n) { return load(n); });
        beat.can = timeline.open();
        for (Picture& p : plain) allocate(p, uint32_t(W), uint32_t(H), AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT);
        for (Picture& p : small) allocate(p, Plain::LW, gpus[0].LH, AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT);
        for (Picture& p : screen) {  // not for the CPU or the DSP, so the GPU may compress it
            const AHardwareBuffer_Desc q{uint32_t(H), uint32_t(W), 1, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY, 0, 0, 0};
            if (AHardwareBuffer_allocate(&q, &p.b)) DIE("no memory for pictures");
        }
        for (Picture& p : made) allocate(p, uint32_t(H), uint32_t(W), AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN);
        layer = parent ? ASurfaceControl_create(parent, "fg_npu") : window ? ASurfaceControl_createFromWindow(window, "fg_npu") : nullptr;
        if (!layer) DIE("no layer");
        // Without it SurfaceFlinger goes by the game's 60 fps, and shows half of our pictures a refresh late.
        ASurfaceTransaction* t = ASurfaceTransaction_create();
        ASurfaceTransaction_setFrameRate(t, layer, 120, ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT);
        ASurfaceTransaction_apply(t);
        ASurfaceTransaction_delete(t);
        tryOut();
        std::printf("GPU: %s, interpolating on the NPU\n", gpus[0].name.c_str());
    }

    std::vector<uint8_t> load(const char* n) {
        FILE* f = std::fopen((dir + "/" + n).c_str(), "rb");
        if (!f) DIE("missing %s", n);
        std::fseek(f, 0, SEEK_END);
        std::vector<uint8_t> d(size_t(std::ftell(f)));
        std::rewind(f);
        if (std::fread(d.data(), 1, d.size(), f) != d.size()) DIE("short %s", n);
        std::fclose(f);
        return d;
    }

    // --- what can go wrong ---
    [[noreturn]] void quit(int code, const char* why) {
        if (layer) {
            ASurfaceTransaction* t = ASurfaceTransaction_create();
            ASurfaceTransaction_setVisibility(t, layer, ASURFACE_TRANSACTION_VISIBILITY_HIDE);
            ASurfaceTransaction_apply(t);
            ASurfaceTransaction_delete(t);
        }
        std::printf("npu: %s\n", why);
        std::fflush(stdout);
        _exit(code);
    }

    // After every made picture: no answer at all, three errors running, or too slow for most of a second and a half.
    int errors = 0;
    std::deque<bool> slow;
    void health(int rc, int64_t took) {
        if (rc == Dsp::STUCK) quit(NO_ANSWER, "no answer");
        errors = rc && rc != Dsp::SLOW ? errors + 1 : 0;
        if (errors >= 3) quit(FAILS, "errors");
        slow.push_back(rc == Dsp::SLOW || took > (beat.ahead ? 30 : 20) * Beat::MS);  // a game at 30 fps leaves more time
        if (slow.size() > 90) slow.pop_front();
        if (std::count(slow.begin(), slow.end(), true) >= 60) quit(TOO_SLOW, "too slow");
    }

    // A failed picture that was handed over before it was made: the real one before it takes its place, which is what is on the screen anyway.
    static void cover(const Map& to, const Map& from, int way) {
        sync(to, DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW), sync(from, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
        const auto* s = reinterpret_cast<const uint32_t*>(from.p);
        auto* d = reinterpret_cast<uint32_t*>(to.p);
        const int row = across();
        for (int by = 0; by < H; by += 20)  // in blocks, for the caches
            for (int bx = 0; bx < W; bx += 20)
                for (int y = by; y < by + 20; ++y)
                    for (int x = bx; x < bx + 20; ++x) d[way == 2 ? (W - 1 - x) * row + y : x * row + H - 1 - y] = s[y * W + x];
        sync(from, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ), sync(to, DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW);
    }

    // Before anything is shown: a soft pattern and the same moved by 12, 6, whose middle is known. Both the picture and the time have to be right.
    void tryOut() {
        const Map &a = plain[0].m, &b = plain[1].m, &o = plain[2].m;
        const auto cell = [](int x, int y) {
            uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
            h = (h ^ h >> 13) * 1274126177u;
            return double((h ^ h >> 16) & 255);
        };
        const auto soft = [&](int x, int y, int z) {
            const int X = (x + 4096) / z, Y = (y + 4096) / z;
            const double u = double((x + 4096) % z) / z, v = double((y + 4096) % z) / z;
            return (cell(X, Y) * (1 - u) + cell(X + 1, Y) * u) * (1 - v) + (cell(X, Y + 1) * (1 - u) + cell(X + 1, Y + 1) * u) * v;
        };
        const auto at = [&](int x, int y, int c) { return uint8_t(.55 * soft(x, y, 61) + .3 * soft(x, y, 17) + .15 * soft(x + 300 * c, y, 29)); };
        const auto put = [&](const Map& m, int dx, int dy) {
            sync(m, DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW);
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    uint8_t* p = m.p + (size_t(y) * size_t(W) + size_t(x)) * 4;
                    for (int c = 0; c < 3; ++c) p[c] = at(x - dx, y - dy, c);
                    p[3] = 255;
                }
            sync(m, DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW);
        };
        std::thread t([&] { put(a, 0, 0); });
        put(b, 12, 6);
        t.join();
        int64_t best = INT64_MAX;
        int rc = 0;
        for (int i = 0; i < 4 && !rc; ++i) {
            const int64_t t0 = now();
            rc = dsp.once(a, b, o, !i);
            best = std::min(best, now() - t0);
        }
        double e = 0;
        size_t n = 0;
        sync(o, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
        for (int y = 64; y < H - 64; y += 3)
            for (int x = 64; x < W - 64; x += 3)
                for (int c = 0; c < 3; ++c, ++n) {
                    const double d = double(o.p[(size_t(y) * size_t(W) + size_t(x)) * 4 + size_t(c)]) - at(x - 6, y - 3, c);
                    e += d * d;
                }
        sync(o, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
        std::printf("npu: tried, rc 0x%x, mean error %.2f, %.1f ms\n", rc, e / double(n), double(best) / 1e6);
        if (rc || e / double(n) > 65 || best > 20 * Beat::MS) quit(TRY_FAILED, "the try before the start failed");  // 65: 30 dB
    }

    // --- to the screen ---
    struct Shot { int64_t want, queued; bool made; uint64_t seq; int64_t at; };
    std::mutex mu;
    std::vector<Shot> back;  // what SurfaceFlinger has said since the last collect()
    struct Ticket { Npu* to; Shot s; };

    static void shown(void* c, ASurfaceTransactionStats* st) {
        Ticket* t = static_cast<Ticket*>(c);
        t->s.at = when(ASurfaceTransactionStats_getPresentFenceFd(st));
        const int f = ASurfaceTransactionStats_getPreviousReleaseFenceFd(st, t->to->layer);
        if (f >= 0) close(f);
        {
            std::lock_guard<std::mutex> l(t->to->mu);
            t->to->back.push_back(t->s);
        }
        delete t;
    }

    int shownWay = 0;
    void send(AHardwareBuffer* b, int way, int64_t want, int64_t queued, bool isMade, int fence) {
        ASurfaceTransaction* t = ASurfaceTransaction_create();
        ASurfaceTransaction_setBuffer(t, layer, b, fence);
        ASurfaceTransaction_setBufferTransparency(t, layer, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE);
        // Placed in the game's own pixels: the layer above has its place and scale, so another shape looks as the game's own. Only when it changes: a transaction with nothing but a buffer may be taken before its fence is done.
        if (way != shownWay) ASurfaceTransaction_setGeometry(t, layer, ARect{0, 0, H, W}, way == 3 ? ARect{0, 0, std::min(planW, planH), std::max(planW, planH)} : ARect{0, 0, std::max(planW, planH), std::min(planW, planH)}, way == 3 ? 0 : way == 2 ? ANATIVEWINDOW_TRANSFORM_ROTATE_90 : ANATIVEWINDOW_TRANSFORM_ROTATE_270);
        shownWay = way;
        ASurfaceTransaction_setDesiredPresentTime(t, want - beat.r / 2);
        ASurfaceTransaction_setOnComplete(t, new Ticket{this, {want, queued, isMade, isMade ? seq : 0, 0}}, shown);
        ASurfaceTransaction_apply(t);
        ASurfaceTransaction_delete(t);
        if (trace) std::printf("%c %lld %lld %lld\n", isMade ? 'M' : 'R', static_cast<long long>(queued), static_cast<long long>(now()), static_cast<long long>(want));
    }

    void collect() {
        std::vector<Shot> b;
        {
            std::lock_guard<std::mutex> l(mu);
            b.swap(back);
        }
        for (const Shot& s : b) {
            if (s.at) beat.phase = std::max(beat.phase, s.at);
            if (s.made) beat.seen(s.at, s.want, doneAt[s.seq % KEPT]);
            if (!s.at) {
                ++lost;
                continue;
            }
            ++out, ++fpsOut;
            late += s.at > s.want + beat.r / 2;
            (s.made ? toMade : toReal).push_back(double(s.at - s.queued) / 1e6);
            if (trace) std::printf("S %d %lld %lld %lld\n", int(!s.made), static_cast<long long>(s.queued), static_cast<long long>(s.want), static_cast<long long>(s.at));
        }
    }

    // --- numbers for the app and the diagnostics, as from live.cpp ---
    int same = 0, in = 0, out = 0, late = 0, lost = 0, dropped = 0, makes = 0, leftOut = 0, caught = 0, covered = 0, fpsIn = 0, fpsOut = 0;
    std::vector<double> took, toMade, toReal;
    std::vector<double> gotAt, drawnAt, hadAt, endAt, realAt;  // after queueing: taken by us, drawn by the game, in our memory, made, and the refresh planned for it
    int64_t windowStart = 0, fpsStart = 0;

    static double pct(std::vector<double>& v, double k) {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        return v[size_t(double(v.size() - 1) * k)];
    }

    void report() {
        const int64_t t = now();
        if (const double s = double(t - fpsStart) / 1e9; s >= 1) {
            const double hz = 1e9 / double(beat.r) / rest.mean;  // at rest only a few pictures are seen
            if (fpsStart && rest.state == Rest::WORK) std::printf("FPS %.0f %.0f\n", fpsIn / s, fpsOut / s);
            else if (fpsStart) std::printf("FPS %.0f %.0f rest\n", hz, hz);
            fpsIn = fpsOut = 0, fpsStart = t;
            std::fflush(stdout);
        }
        const double s = double(t - windowStart) / 1e9;
        if (s < 5) return;
        if (windowStart)
            std::printf("STAT engine=npu source=%s same=%d rest=%d in_fps=%.1f dropped=%d made=%d out_fps=%.1f late=%.2f%% lost=%d left_out=%d covered=%d caught_up=%d npu_ms=%.2f npu_p95=%.2f room_ms=%.1f ahead=%d "
                        "behind_ms=%.1f stamp_to_mid_ms=%.1f stamp_to_real_ms=%.1f real_p95=%.1f got_ms=%.1f drawn_ms=%.1f had_ms=%.1f had_p95=%.1f made_ms=%.1f made_p95=%.1f planned_ms=%.1f\n", reader ? "mirror" : "tap", same, int(rest.state != Rest::WORK), in / s, dropped, makes, out / s, out ? 100.0 * late / out : 0.0, lost, leftOut, covered, caught,
                        pct(took, .5), pct(took, .95), double(beat.margin) / 1e6, int(beat.ahead), double(intake.behind) / 1e6, pct(toMade, .5), pct(toReal, .5), pct(toReal, .95),
                        pct(gotAt, .5), pct(drawnAt, .5), pct(hadAt, .5), pct(hadAt, .95), pct(endAt, .5), pct(endAt, .95), pct(realAt, .5));
        std::fflush(stdout);
        same = in = out = late = lost = dropped = makes = leftOut = caught = covered = 0;
        took.clear(), toMade.clear(), toReal.clear();
        gotAt.clear(), drawnAt.clear(), hadAt.clear(), endAt.clear(), realAt.clear();
        windowStart = t;
    }

    // --- faults on purpose, FG_NPU_TEST=1 only: the test game (tools/npu_lab) paints which into its picture ---
    const bool test = std::getenv("FG_NPU_TEST") != nullptr;
    int faultOf(const Map& m) {
        int c = 0;
        sync(m, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
        for (int i = 0; i < 4; ++i) c |= (m.p[(size_t(24) * W + size_t(i + 16) * 32 + 16) * 4 + 1] > 127) << i;
        sync(m, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
        return c;
    }

    // --- the work ---
    static constexpr size_t KEPT = 256;
    uint64_t seq = 0, serial = 0, prepared = 0;  // prepared: the picture the DSP took as the newer one last
    int64_t doneAt[KEPT] = {};
    int hidden = 0;  // new pictures until our layer comes back

    void change() {
        layers(false, !reader || rest.state != Rest::AWAY);
        if (rest.state != Rest::WORK) return;
        hidden = 6;
        beat.clear();
    }

    // How much two small pictures differ, in pieces of 16 pixels.
    static constexpr int PIECE = 64;
    uint32_t pieces() const { return Plain::LW * 4 / PIECE * gpus[0].LH; }
    uint32_t differ(const Map& a, const Map& b) const {
        sync(a, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ), sync(b, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
        uint32_t n = 0;
        for (size_t i = 0, end = size_t(pieces()) * PIECE; i < end; i += PIECE) n += std::memcmp(a.p + i, b.p + i, PIECE) != 0;
        sync(a, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ), sync(b, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
        return n;
    }

    void run(double seconds) {
        const int64_t end = now() + int64_t(seconds * 1e9);
        setpriority(PRIO_PROCESS, 0, -10);  // less waiting for a CPU core; harmless if refused
        prctl(PR_SET_TIMERSLACK, 1000);
        const Picture* last = nullptr;
        bool started = false, skip = false;
        int64_t before = 0;
        std::deque<int64_t> gaps;
        size_t n = 0, k = 0;
        const Picture* lastSmall = nullptr;  // of the mirror's last picture
        struct Flight { bool on; Plain* gpu; Picture *p, *s, *real; In in; int64_t at; } next{};
        const auto submit = [&](Flight& f, In& in) {
            f = {false, &gpus[n % 2], &plain[n % OURS], &small[n % OURS], &screen[n % OURS], in, now()};
            f.in.hb = nullptr, f.in.im = nullptr, f.in.fd = -1;  // what is given back stays with `in`
            f.p->way = turn;
            ++n;
            f.gpu->take(in.hb, in.fd, f.p->b, started || reader ? f.s->b : nullptr, f.real->b, pixels(f.p->way), in.tall, in.queued);
            in.fd = -1;
            giveBack(in, f.gpu->done());
        };
        // A picture of the mirror that comes while the NPU works has its copy asked for at once. Asked for only afterwards, our short pass
        // stood in line behind the game's next picture, and was late again for the one after: 23 ms instead of 9, for good, after a single late one.
        std::mutex mine;  // what submit() uses: this loop's, but while it waits in `aside`
        std::condition_variable wake;
        bool busy = false, over = false;
        std::thread early([&] {
            setpriority(PRIO_PROCESS, 0, -10);
            prctl(PR_SET_TIMERSLACK, 1000);
            std::unique_lock<std::mutex> l(mine);
            while (!over) {
                if (!busy || next.on) {
                    wake.wait(l);
                    continue;
                }
                l.unlock();
                pollfd p{bell, POLLIN, 0};
                const bool rung = poll(&p, 1, 2) > 0;
                l.lock();
                In in;
                if (rung && busy && !next.on && latest(&in, false)) submit(next, in), next.on = true;
            }
        });
        const auto aside = [&](const auto& work) {
            if (!reader || !started) return work();
            busy = true;
            mine.unlock();
            wake.notify_one();
            work();
            mine.lock();
            busy = false;
        };
        std::unique_lock<std::mutex> held(mine);
        while (now() < end) {
            if (const int64_t c = refreshNow.exchange(0); c && std::abs(c - beat.r) > beat.r / 50) {
                beat.rate(c);
                rest.rateChanged();
                std::printf("refresh now %.3f ms\n", double(c) / 1e6);
            }
            collect();
            report();
            if (rest.time(now())) change();
            In in;
            int got = 0;
            if (next.on) {  // its copy is on the way; given up where the game has finished a newer one meanwhile
                next.on = false;
                drain();
                size_t newer = came.size();
                while (newer && !finished(came[newer - 1].fd)) --newer;
                if (there()) got = skip && !came.empty() ? 1 + take(came.size() - 1, &in) : newer ? 1 + take(newer - 1, &in) : 1;
                if (got == 1) in = next.in;
            } else got = latest(&in, skip);
            if (!got) {
                pollfd p{line(), POLLIN, 0};
                poll(&p, 1, 10);
                continue;
            }
            if (reader) {
                if (rest.state == Rest::AWAY) {  // left over from before
                    giveBack(in);
                    continue;
                }
                if (in.hb) submit(next, in);  // or it is on the way already
                in = next.in;
                next.gpu->begun(), next.gpu->top();
                const uint32_t changed = lastSmall ? differ(lastSmall->m, next.s->m) : pieces();
                if (sift.hold(in.queued, beat.r, changed, pieces())) {  // no picture: its place is taken by the next one
                    --n, ++same;
                    continue;
                }
                lastSmall = next.s;
            }
            const int gap = before ? int(double(in.queued - before) / double(beat.r) + .5) : 100;
            if (gap < 12) {
                gaps.push_back(in.queued - before);
                if (gaps.size() > 15) gaps.pop_front();
            }
            before = in.queued;
            if (rest.state != Rest::AWAY) ++this->in, ++fpsIn, dropped += got - 1;
            if (!noRest && rest.picture(gap, now())) change();
            if (rest.state != Rest::WORK) {  // nothing to interpolate: the game itself is on the screen
                if (reader) next.gpu->whole(), next.p->serial = ++serial, last = next.p;  // the older ones are overwritten meanwhile
                else giveBack(in);
                continue;
            }
            if (skip && got > 1) skip = false, ++caught, beat.caughtUp();

            if (in.hb) submit(next, in);
            const Flight f = next;
            Plain& gpu = *f.gpu;
            Picture &p = *f.p, &s = *f.s, &real = *f.real;
            const int fault = test && last ? faultOf(last->m) : 0;
            // While the GPU is full the game hands over pictures long before they are drawn. The copy of the one after this is asked for
            // now: asked for only once the NPU is free, it would stand behind yet another picture of the game. Not for lighter games: nothing to gain there.
            next.on = false;
            if (started) {
                if (!reader) drain();
                if (!reader && intake.behind && !came.empty()) {
                    In after;
                    take(0, &after);
                    submit(next, after);
                    next.on = true;
                }
            }
            gpu.begun();
            p.serial = ++serial;
            gotAt.push_back(double(f.at - f.in.queued) / 1e6);
            if (!last || !started) {
                gpu.whole();
                if (last) {
                    if (dsp.once(last->m, p.m, made[0].m, true) || !dsp.start()) quit(TRY_FAILED, "the first picture failed");
                    started = true, prepared = p.serial;
                }
                last = &p;
                continue;
            }

            const Picture& o = made[k++ % MADE];
            const auto draw = [&] {
                if (fault) gpu.whole();
                if (fault == 4) kill(getpid(), SIGKILL);
                const bool both = prepared != last->serial;
                int rc = dsp.make(last->m, p.m, o.m, &s.m, p.way, both, gpu.working(), [&] { gpu.top(); }, [&] { gpu.whole(); }, fault == 3);
                if (dsp.sent) prepared = !rc || rc == Dsp::SLOW ? p.serial : 0;
                if (fault == 1) usleep(20000);
                if (fault == 2) rc = 0x77;
                took.push_back(dsp.sent ? double(now() - dsp.began) / 1e6 : 0);
                return rc;
            };
            // gpu.take() may have waited for the game; what SurfaceFlinger says meanwhile counts for this picture
            const bool ahead = beat.ahead;
            int rc = 0;
            aside([&] {
                if (ahead) gpu.whole();
                else rc = draw();
            });
            if (gpu.timed && gaps.size() == 15) {
                std::vector<int64_t> z(gaps.begin(), gaps.end());
                std::nth_element(z.begin(), z.begin() + 7, z.end());
                if (intake.stuck(gpu.drawn, gpu.had, z[7])) skip = true;
            }
            if (gpu.timed) intake.ready(gpu.drawn, beat.r), drawnAt.push_back(double(gpu.drawn) / 1e6), hadAt.push_back(double(gpu.had) / 1e6);
            if (trace && gpu.timed) std::printf("T %lld got %.1f drawn %.1f had %.1f made %.1f\n", static_cast<long long>(f.in.queued), double(f.at - f.in.queued) / 1e6, double(gpu.drawn) / 1e6, double(gpu.had) / 1e6, double(now() - f.in.queued) / 1e6);
            gpu.timed = false;
            collect();
            const int64_t stamp = intake.stamp(f.in.frame, f.in.queued);  // evened out where the GPU is far behind: such a game queues in fits and starts
            Beat::Slot at = beat.next(stamp, now());
            if (rc) at.make = false, beat.leftOut();
            if (at.make) {
                ++seq, ++makes;
                doneAt[seq % KEPT] = 0;
                send(o.b, p.way, at.made, f.in.queued, true, ahead ? timeline.fence(seq) : -1);
            } else ++leftOut;
            if (at.show) send(real.b, p.way, at.real, f.in.queued, false, gpu.upright());
            if (ahead) {
                aside([&] { rc = draw(); });
                if (rc && at.make) cover(o.m, last->m, p.way), ++covered;
                beat.made(stamp, now());
                if (at.make) timeline.signal(seq), doneAt[seq % KEPT] = now();
            }
            endAt.push_back(double((dsp.sent ? dsp.began : now()) - f.in.queued) / 1e6 + took.back());
            realAt.push_back(double(at.real - f.in.queued) / 1e6);
            health(rc, int64_t(took.back() * 1e6));
            last = &p;
            if (hidden && !--hidden) layers(true, true);
        }
        over = true;
        held.unlock();
        wake.notify_one();
        early.join();
    }
};

Npu& npu = *new Npu;  // never destroyed: the DSP call and the callbacks outlive main()

// Tells the broker of a change of the refresh rate within some refreshes ("SCREEN <rate>"), as in live.cpp.
struct ScreenWatch {
    AChoreographer* c = nullptr;
    int64_t last = 0, step = 0, told = 0;
    int same = 0;

    static void tick(int64_t t, void* p) {
        auto& w = *static_cast<ScreenWatch*>(p);
        const int64_t d = t - w.last;
        w.last = t;
        if (d > 0 && std::abs(d - w.step) < w.step / 10) ++w.same;
        else w.step = d, w.same = 1;
        if (w.same == 3 && std::abs(d - w.told) > w.told / 10) {
            w.told = d;
            std::printf("SCREEN %.2f\n", 1e9 / double(d));
            std::fflush(stdout);
        }
        AChoreographer_postFrameCallback64(w.c, tick, p);
    }
};
}  // namespace

#define JAVA(type, name) extern "C" JNIEXPORT type JNICALL Java_Live_##name

#ifdef FEED_TAP
JAVA(jboolean, tap)(JNIEnv*, jclass, jint uid, jboolean checked, jlong buffer, jint layer, jboolean) {
    npu.tapLayer = uint32_t(layer);
    return npu.tapListenOn(uint32_t(uid), checked, uint64_t(buffer));
}
JAVA(jboolean, tapShown)(JNIEnv*, jclass, jlong buffer) { return npu.tapShown(uint64_t(buffer)); }
JAVA(jboolean, tapSilent)(JNIEnv*, jclass) { return npu.tapSilent(); }
JAVA(jboolean, tapOurs)(JNIEnv*, jclass, jlong buffer, jint layer) { return npu.tapOurs(uint64_t(buffer), uint32_t(layer)); }
#endif

JAVA(jobject, open)(JNIEnv* env, jclass c, jstring dir, jobject surface, jint, jint, jboolean, jboolean trace) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const char* d = env->GetStringUTFChars(dir, nullptr);
    npu.dir = d;
    env->ReleaseStringUTFChars(dir, d);
    npu.trace |= trace == JNI_TRUE;
    const auto number = [&](const char* n) { return env->GetStaticIntField(c, env->GetStaticFieldID(c, n, "I")); };
    npu.planW = number("W"), npu.planH = number("H");
    const int across = number("intoW"), down = number("intoH");
    bool tapped = false;
#ifdef FEED_TAP
    tapped = npu.tapped, npu.tapW = npu.planW, npu.tapH = npu.planH;
#endif
    // Android 14 and later know Live's layer itself; before that there is only the way through its surface (Android 10).
    ASurfaceControl* parent = nullptr;
    using Known = ASurfaceControl* (*)(JNIEnv*, jobject);
    if (const auto known = reinterpret_cast<Known>(dlsym(dlopen("libandroid.so", RTLD_NOW), "ASurfaceControl_fromJava")))
        parent = known(env, env->GetStaticObjectField(c, env->GetStaticFieldID(c, "sc", "Landroid/view/SurfaceControl;")));
    npu.open(parent, parent ? nullptr : ANativeWindow_fromSurface(env, surface), std::max(across, down), std::min(across, down));
    return tapped ? nullptr : ANativeWindow_toSurface(env, npu.mirror(across, down));  // null: the tap brings the pictures
}

JAVA(void, run)(JNIEnv* env, jclass c, jdouble seconds, jstring) {
    const jmethodID m = env->GetStaticMethodID(c, "layers", "(ZZ)V");
    npu.layers = [=](bool overlay, bool mirror) { env->CallStaticVoidMethod(c, m, jboolean(overlay), jboolean(mirror)); };
    std::thread([] {
        ALooper_prepare(0);
        static ScreenWatch w;
        if (!(w.c = AChoreographer_getInstance())) return;
        AChoreographer_postFrameCallback64(w.c, ScreenWatch::tick, &w);
        while (ALooper_pollOnce(-1, nullptr, nullptr, nullptr) != ALOOPER_POLL_ERROR) {}
    }).detach();
    npu.run(seconds);
}

JAVA(jboolean, drawHud)(JNIEnv*, jclass, jobject, jint, jint, jint, jint) { return JNI_FALSE; }  // a layer of its own
JAVA(void, refresh)(JNIEnv*, jclass, jdouble hz) { if (hz >= 20 && hz <= 500) npu.refreshNow = int64_t(1e9 / hz); }
JAVA(void, turned)(JNIEnv*, jclass, jint way) { npu.turn = way; }
