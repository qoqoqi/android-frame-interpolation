// What the SurfaceFlinger tap (sf_tap.cpp) sends to the interpolation process, over a SOCK_SEQPACKET unix socket.
// Plan and limits: ../docs/COMPOSITOR_PATH.md. Nothing here runs in the game's process.
//
// Two kinds of message go from the tap to us, one buffer handle or fence at most in each:
//   BUFFER: a buffer of the chosen layer is seen for the first time and gets a slot. The buffer itself follows as the
//           next message, sent by AHardwareBuffer_sendHandleToUnixSocket (by send_fd in the tests).
//   FRAME:  the game queued that slot for display. Carries the acquire fence when the buffer is not drawn yet.
// One goes from us to the tap:
//   WANT:   the uid of the app to follow, 0 for none. The tap sends nothing before the first WANT.
//
// The tap never waits: every send is non-blocking, and a full socket costs the frame, not a SurfaceFlinger refresh.
// A BUFFER whose handle could not follow ends the connection, so the two sides can never disagree about a slot.
#pragma once
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace tap {

constexpr uint32_t MAGIC = 0x50544746;  // "FGTP"
constexpr uint16_t VERSION = 1;
constexpr uint32_t SLOTS = 8;  // games queue 2 to 4 buffers; more slots than that only hide a leak
constexpr char SOCKET[] = "fg_tap";  // abstract name; who may listen: peer_ok in tap.cpp
// WANT: frame = layer (producer id) to follow, 0 for the largest steady one, ALL_LAYERS for every layer of the app
// (a peer that has to find out which one it wants); top bit: the peer checked that the app shows no secure window
constexpr uint32_t ALL_LAYERS = 0xffffffff;

enum Kind : uint16_t { BUFFER = 1, FRAME = 2, WANT = 3 };
enum Flag : uint32_t { HAS_FD = 1 };

struct Msg {
    uint32_t magic = MAGIC;
    uint16_t version = VERSION;
    uint16_t kind = 0;
    uint32_t flags = 0;
    uint32_t slot = 0;      // BUFFER, FRAME
    uint32_t width = 0, height = 0, format = 0;  // BUFFER
    uint32_t uid = 0;       // WANT: the app to follow; BUFFER, FRAME: the app that sent it
    uint64_t usage = 0;     // BUFFER
    uint64_t frame = 0;     // FRAME: the game's own frame number
    int64_t queued = 0;     // FRAME: CLOCK_MONOTONIC ns when SurfaceFlinger received it
    int64_t desired = 0;    // FRAME: the present time the game asked for, 0 for as soon as possible
};
static_assert(sizeof(Msg) == 64, "the layout is the protocol");

enum Sent { OK, BUSY, GONE };

// One message and at most one descriptor, never blocking. `fd` stays the caller's.
inline Sent put(int sock, const Msg& m, int fd = -1) {
    Msg c = m;
    c.flags = (c.flags & ~HAS_FD) | (fd >= 0 ? uint32_t(HAS_FD) : 0u);
    iovec io{&c, sizeof c};
    alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int))] = {};
    msghdr h{};
    h.msg_iov = &io, h.msg_iovlen = 1;
    if (fd >= 0) {
        h.msg_control = ctl, h.msg_controllen = sizeof ctl;
        cmsghdr* x = CMSG_FIRSTHDR(&h);
        x->cmsg_level = SOL_SOCKET, x->cmsg_type = SCM_RIGHTS, x->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(x), &fd, sizeof fd);
    }
    for (;;) {
        const ssize_t n = sendmsg(sock, &h, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n == ssize_t(sizeof c)) return OK;
        if (n < 0 && errno == EINTR) continue;
        return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) ? BUSY : GONE;
    }
}

// The next message. Returns false when the peer is gone or sent something that is not this protocol; the caller then
// closes the socket. With MSG_DONTWAIT, false with errno EAGAIN means only that nothing is there yet; any other errno
// means the connection is over. `fd` gets the descriptor that came with it, or -1. Descriptors nobody asked for are
// closed.
inline bool take(int sock, Msg* m, int* fd, int flags = 0) {
    *fd = -1;
    Msg c;
    iovec io{&c, sizeof c};
    alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int) * 4)] = {};
    msghdr h{};
    h.msg_iov = &io, h.msg_iovlen = 1, h.msg_control = ctl, h.msg_controllen = sizeof ctl;
    ssize_t n;
    while ((n = recvmsg(sock, &h, flags | MSG_CMSG_CLOEXEC)) < 0 && errno == EINTR) {}
    int got[4], count = 0;
    for (cmsghdr* x = n >= 0 ? CMSG_FIRSTHDR(&h) : nullptr; x; x = CMSG_NXTHDR(&h, x))
        if (x->cmsg_level == SOL_SOCKET && x->cmsg_type == SCM_RIGHTS)
            for (size_t i = 0; i < (x->cmsg_len - CMSG_LEN(0)) / sizeof(int) && count < 4; ++i)
                std::memcpy(&got[count++], CMSG_DATA(x) + i * sizeof(int), sizeof(int));
    const bool good = n == ssize_t(sizeof c) && !(h.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) && c.magic == MAGIC &&
                      c.version == VERSION && c.kind >= BUFFER && c.kind <= WANT && c.slot < SLOTS &&
                      count == ((c.flags & HAS_FD) ? 1 : 0);
    if (!good) {
        const bool later = n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
        for (int i = 0; i < count; ++i) close(got[i]);
        // recvmsg sets no errno for a closed peer (n == 0) or a bad message, so a stale EAGAIN must not survive.
        errno = later ? EAGAIN : n == 0 ? ECONNRESET : n < 0 && errno != EAGAIN ? errno : EPROTO;
        return false;
    }
    if (count) *fd = got[0];
    *m = c;
    return true;
}

// The tap's side: gives each new buffer a slot and announces it before its first frame.
// `id` names a buffer across calls (a GraphicBuffer id in SurfaceFlinger); `send_buffer(sock)` sends that buffer itself
// as one message and returns a Sent.
struct Announcer {
    uint64_t key[SLOTS] = {};
    bool known[SLOTS] = {};
    uint64_t used[SLOTS] = {};
    uint64_t tick = 0;

    void reset() { *this = Announcer(); }

    // Sends the frame of buffer `id`, announcing it first if needed. GONE means: close the socket and reset().
    template <class SendBuffer>
    Sent frame(int sock, uint64_t id, Msg buffer, Msg frame, int fence, SendBuffer send_buffer) {
        uint32_t s = SLOTS;
        for (uint32_t i = 0; i < SLOTS; ++i)
            if (known[i] && key[i] == id) s = i;
        if (s == SLOTS) {
            s = 0;  // the slot used least recently; a buffer the game dropped is never asked for again
            for (uint32_t i = 1; i < SLOTS; ++i)
                if (!known[i] || (known[s] && used[i] < used[s])) s = i;
            buffer.kind = BUFFER, buffer.slot = s;
            const Sent a = put(sock, buffer);
            if (a != OK) return a;  // nothing announced yet, both sides still agree
            known[s] = false;       // half announced until the handle is through
            if (send_buffer(sock) != OK) return GONE;
            key[s] = id, known[s] = true;
        }
        used[s] = ++tick;
        frame.kind = FRAME, frame.slot = s;
        return put(sock, frame, fence);
    }
};

// Our side. `B` is what a slot holds (an AHardwareBuffer* on the device); `recv_buffer(sock, B*)` reads the message
// that follows a BUFFER, `release(B)` lets a buffer go. next() returns the next FRAME, with its buffer in slot[m.slot];
// false means: close the socket and reset() (the tap starts over with new slots when it connects again).
template <class B> struct Receiver {
    B slot[SLOTS] = {};
    bool have[SLOTS] = {};

    template <class Release> void reset(Release release) {
        for (uint32_t i = 0; i < SLOTS; ++i)
            if (have[i]) release(slot[i]), have[i] = false;
    }

    template <class RecvBuffer, class Release>
    bool next(int sock, Msg* m, int* fence, RecvBuffer recv_buffer, Release release) {
        for (;;) {
            if (!take(sock, m, fence)) return false;
            if (m->kind == FRAME) {
                if (have[m->slot]) return true;
                if (*fence >= 0) close(*fence);
                return false;  // a frame of a slot never announced: not this protocol
            }
            if (*fence >= 0) close(*fence), *fence = -1;
            if (m->kind != BUFFER) continue;  // WANT goes the other way
            B b{};
            if (!recv_buffer(sock, &b)) return false;
            if (have[m->slot]) release(slot[m->slot]);
            slot[m->slot] = b, have[m->slot] = true;
        }
    }
};

}  // namespace tap
