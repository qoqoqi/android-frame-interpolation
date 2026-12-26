// g++ -std=c++17 -Wall -Wextra wire_test.cpp -o wire_test && ./wire_test
// The protocol between the SurfaceFlinger tap and the interpolation, on Linux: a pipe stands in for the buffer.
#include "wire.hpp"
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <vector>

namespace {
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failed += !ok;
}
bool open_fd(int fd) { return fcntl(fd, F_GETFD) != -1; }
void make_pipe(int (&x)[2]) {
    if (pipe(x)) std::perror("pipe"), std::exit(2);
}
int fds_open() {
    int n = 0;
    for (int fd = 0; fd < 256; ++fd) n += open_fd(fd);
    return n;
}

struct Pair {
    int tap = -1, us = -1;
    Pair() {
        int s[2];
        socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, s);
        tap = s[0], us = s[1];
    }
    ~Pair() {
        if (tap >= 0) close(tap);
        if (us >= 0) close(us);
    }
};

// A "buffer" is the read end of a pipe; its identity is its inode.
struct Buf { int fd = -1; };
ino_t inode(int fd) {
    struct stat st{};
    fstat(fd, &st);
    return st.st_ino;
}
auto sender(int fd) {
    return [fd](int sock) { tap::Msg m; m.kind = tap::BUFFER; return tap::put(sock, m, fd); };  // stands in for AHardwareBuffer_sendHandleToUnixSocket
}
bool recv_buf(int sock, Buf* b) {
    tap::Msg m;
    return tap::take(sock, &m, &b->fd) && b->fd >= 0;
}
void release(Buf b) { close(b.fd); }
}  // namespace

int main() {
    const int before = fds_open();
    {
        Pair p;
        int pipes[3][2];
        for (auto& x : pipes) make_pipe(x);
        tap::Announcer a;
        tap::Receiver<Buf> r;
        tap::Msg b, f, got;
        b.width = 1920, b.height = 1080;
        int fence = -1;
        bool all = true;
        // the game cycles through three buffers, twice
        for (int k = 0; k < 6; ++k) {
            const int i = k % 3;
            f.frame = k;
            f.queued = 1000 + k;
            all &= a.frame(p.tap, 100 + i, b, f, -1, sender(pipes[i][0])) == tap::OK;
            all &= r.next(p.us, &got, &fence, recv_buf, release);
            all &= got.frame == uint64_t(k) && got.queued == 1000 + k && fence == -1;
            all &= inode(r.slot[got.slot].fd) == inode(pipes[i][0]);
        }
        check(all, "three buffers in turn: each frame arrives with its own buffer");
        int slots = 0;
        for (bool h : r.have) slots += h;
        check(slots == 3, "a buffer is announced once, not with every frame");

        // a fence comes along with its frame
        int ev[2];
        make_pipe(ev);
        a.frame(p.tap, 100, b, f, ev[0], sender(pipes[0][0]));
        r.next(p.us, &got, &fence, recv_buf, release);
        check(fence >= 0 && inode(fence) == inode(ev[0]), "the acquire fence arrives with the frame");
        if (fence >= 0) close(fence);
        close(ev[0]), close(ev[1]);

        // more buffers than slots: the oldest slot is given to the new one, and both sides agree
        std::vector<int> extra;
        all = true;
        for (int k = 0; k < int(tap::SLOTS) + 3; ++k) {
            int x[2];
            make_pipe(x);
            extra.push_back(x[0]), extra.push_back(x[1]);
            all &= a.frame(p.tap, 500 + k, b, f, -1, sender(x[0])) == tap::OK;
            all &= r.next(p.us, &got, &fence, recv_buf, release) && inode(r.slot[got.slot].fd) == inode(x[0]);
        }
        check(all, "a game that makes new buffers all the time: slots are reused, never confused");
        for (int x : extra) close(x);
        for (auto& x : pipes) close(x[0]), close(x[1]);
        r.reset(release);
    }
    {
        Pair p;
        int one = 4096;
        setsockopt(p.tap, SOL_SOCKET, SO_SNDBUF, &one, sizeof one);
        tap::Msg m;
        m.kind = tap::FRAME;
        tap::Sent s = tap::OK;
        int n = 0;
        while (s == tap::OK && n < 100000) s = tap::put(p.tap, m), ++n;
        check(s == tap::BUSY, "nobody reading: the tap is told BUSY at once instead of waiting");

        int x[2];
        make_pipe(x);
        tap::Announcer a;
        int calls = 0;
        const tap::Sent r = a.frame(p.tap, 7, m, m, -1, [&](int) { ++calls; return tap::OK; });
        check(r == tap::BUSY && calls == 0 && !a.known[0], "full socket: the buffer is not half announced");
        close(x[0]), close(x[1]);
    }
    {
        Pair p;
        tap::Announcer a;
        tap::Msg m;
        const tap::Sent r = a.frame(p.tap, 7, m, m, -1, [](int) { return tap::BUSY; });
        check(r == tap::GONE, "the handle could not follow its announcement: the connection is to end");
    }
    {
        Pair p;
        close(p.us), p.us = -1;
        tap::Msg m;
        check(tap::put(p.tap, m) == tap::GONE, "the interpolation has quit: GONE, and no SIGPIPE");
    }
    {
        Pair p;
        tap::Msg bad, got;
        bad.magic = 1;
        int x[2], fd;
        make_pipe(x);
        tap::put(p.tap, bad, x[0]);
        const bool refused = !tap::take(p.us, &got, &fd);
        close(x[0]), close(x[1]);
        check(refused && fd == -1, "not this protocol: refused, and the descriptor that came with it closed");

        tap::Msg frame;
        frame.kind = tap::FRAME, frame.slot = 3;
        tap::put(p.tap, frame);
        tap::Receiver<Buf> r;
        int fence;
        check(!r.next(p.us, &got, &fence, recv_buf, release), "a frame for a slot never announced is refused");

        frame.slot = tap::SLOTS;
        tap::put(p.tap, frame);
        check(!tap::take(p.us, &got, &fd), "a slot out of range is refused");

        char junk[10] = {};
        send(p.tap, junk, sizeof junk, 0);
        check(!tap::take(p.us, &got, &fd), "a message of the wrong size is refused");
    }
    {
        Pair p;
        tap::Msg got;
        int fd;
        close(p.tap), p.tap = -1;
        errno = EAGAIN;  // left over from an earlier call, as on the tap's thread
        const bool r = tap::take(p.us, &got, &fd, MSG_DONTWAIT);
        check(!r && errno != EAGAIN, "the other end has closed: not mistaken for nothing to read yet");
    }
    check(fds_open() == before, "no descriptor left open");
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
