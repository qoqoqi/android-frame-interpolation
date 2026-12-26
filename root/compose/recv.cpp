// fgrecv: the receiving end of the tap's line, for checking it on the device (run as root: the tap talks only to root).
//   fgrecv <uid> [seconds] [layer]
// Listens on the abstract socket fg_tap, asks the tap for the app's frames once it connects (saying the secure check
// was done: only use it with an app that shows no secure window), and prints once a second what came: frames, buffer
// size and format, the layer, how long after SurfaceFlinger got a frame it was here, and how long until it was drawn.
#include <android/hardware_buffer.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <set>
#include <vector>

#include "wire.hpp"

static int64_t now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}

static double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int main(int argc, char** argv) {
    if (argc < 2) return std::fprintf(stderr, "usage: fgrecv <uid> [seconds] [layer]\n"), 2;
    const uint32_t uid = uint32_t(std::strtoul(argv[1], nullptr, 10));
    const double seconds = argc > 2 ? std::atof(argv[2]) : 10;
    const uint32_t layer = argc > 3 ? uint32_t(std::strtoul(argv[3], nullptr, 10)) : 0;
    const bool every = std::getenv("FG_EVERY");  // one line per frame: when SurfaceFlinger got it, its number, its layer
    const int l = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path + 1, tap::SOCKET, sizeof tap::SOCKET - 1);
    const socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + 1 + sizeof tap::SOCKET - 1);
    if (bind(l, reinterpret_cast<sockaddr*>(&a), len) || listen(l, 1)) return std::perror("listen"), 1;
    std::printf("waiting for the tap (it tries once a second)\n");
    std::fflush(stdout);
    const int s = accept4(l, nullptr, nullptr, SOCK_CLOEXEC);
    ucred who{};
    socklen_t wl = sizeof who;
    getsockopt(s, SOL_SOCKET, SO_PEERCRED, &who, &wl);
    std::printf("tap connected: pid %d uid %u\n", int(who.pid), who.uid);
    tap::Msg w;
    w.kind = tap::WANT, w.uid = uid, w.frame = (uint64_t(1) << 63) | layer;
    if (tap::put(s, w) != tap::OK) return std::printf("could not ask\n"), 1;

    tap::Receiver<AHardwareBuffer*> rx;
    const auto recv_buffer = [](int from, AHardwareBuffer** b) { return AHardwareBuffer_recvHandleFromUnixSocket(from, b) == 0; };
    const auto release = [](AHardwareBuffer* b) { AHardwareBuffer_release(b); };
    const int64_t end = now() + int64_t(seconds * 1e9);
    int64_t second = now();
    int frames = 0, fenced = 0, total = 0, buffers = 0;
    std::vector<double> here, drawn;
    std::set<uint64_t> layers;
    tap::Msg last{};
    uint64_t lastFrame = 0;
    int skippedFrames = 0;
    while (now() < end) {
        pollfd p{s, POLLIN, 0};
        if (poll(&p, 1, 200) <= 0) continue;
        tap::Msg m;
        int fence;
        bool announcedBefore[tap::SLOTS];
        std::copy(rx.have, rx.have + tap::SLOTS, announcedBefore);
        if (!rx.next(s, &m, &fence, recv_buffer, release)) {
            std::printf("line ended\n");
            break;
        }
        for (uint32_t i = 0; i < tap::SLOTS; ++i) buffers += rx.have[i] && !announcedBefore[i];
        const int64_t t = now();
        here.push_back((t - m.queued) / 1e6);
        if (every) std::printf("Q %lld %llu %llu\n", (long long)m.queued, (unsigned long long)m.frame, (unsigned long long)m.usage);
        if (fence >= 0) {
            ++fenced;
            if (every && total < 3) {  // what kind of file it is: a sync file, or something else (the layout would be wrong)
                char p[48], to[128] = {};
                std::snprintf(p, sizeof p, "/proc/self/fd/%d", fence);
                if (readlink(p, to, sizeof to - 1) > 0) std::printf("F %s\n", to);
            }
            pollfd f{fence, POLLIN, 0};
            poll(&f, 1, 100);  // the tool may wait; the interpolation would hand the fence to the GPU instead
            drawn.push_back((now() - m.queued) / 1e6);
            close(fence);
        }
        if (lastFrame && m.frame > lastFrame + 1) skippedFrames += int(m.frame - lastFrame - 1);
        lastFrame = m.frame;
        layers.insert(m.usage);
        last = m;
        ++frames, ++total;
        if (t - second >= 1000000000) {
            AHardwareBuffer_Desc d{};
            if (rx.have[m.slot]) AHardwareBuffer_describe(rx.slot[m.slot], &d);
            std::printf("%d fps, buffer %ux%u fmt %u usage 0x%llx, layer %llu, slot %u, new buffers %d, here %.2f ms after SF got it, drawn %.2f ms (%d with fence), game frames skipped %d\n",
                        frames, d.width, d.height, d.format, (unsigned long long)d.usage, (unsigned long long)last.usage, m.slot,
                        buffers, median(here), median(drawn), fenced, skippedFrames);
            std::fflush(stdout);
            frames = fenced = buffers = skippedFrames = 0;
            here.clear(), drawn.clear();
            second = t;
        }
    }
    rx.reset(release);
    std::printf("total %d frames from layers:", total);
    for (uint64_t x : layers) std::printf(" %llu", (unsigned long long)x);
    std::printf("\n");
    close(s);
    close(l);
    return 0;
}
