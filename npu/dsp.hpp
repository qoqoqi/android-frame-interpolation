// Calls the program on the compute DSP (dsp/) through the system's own libcdsprpc.so, as an ordinary user: no root, nothing signed.
// How the calls look is from Qualcomm's public FastRPC (BSD-3-Clause, github.com/quic/fastrpc) and lightforge-hvx (MIT); none of their
// code is here. Whoever includes this has now().
#pragma once
#include "dsp/share.h"

#include <dlfcn.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>

namespace {
struct Map { uint8_t* p = nullptr; int fd = -1; uint32_t stride = 0; size_t size = 0; };  // a picture in memory the CPU and the DSP see

struct Dsp {
    enum { SLOW = 0x98, STUCK = 0x99 };  // no answer yet; none for so long, or the DSP side has ended
    int64_t began = 0;  // when the NPU had what it needs, of the last call
    bool never = false;  // it will not work here at any time: no such DSP, or one older than V73
    bool sent = false;  // whether the last call reached it: not while it still owes the one before

    // `panel`: the height of the pictures, 1080, or 960 for 1280x960. The program picks its part by it.
    bool open(const std::string& dir, int panel) {
        const std::string path = dir + ";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/vendor/dsp";
        setenv("ADSP_LIBRARY_PATH", path.c_str(), 1), setenv("DSP_LIBRARY_PATH", path.c_str(), 1);
        void* l = dlopen("libcdsprpc.so", RTLD_NOW);
        never = true;
        if (!l) return say(dlerror());
        const auto f = [&](auto& to, const char* name) { return (to = reinterpret_cast<std::decay_t<decltype(to)>>(dlsym(l, name))) != nullptr; };
        int (*session)(uint32_t, void*, uint32_t);
        int (*start)(const char*, uint64_t*);
        int (*control)(uint64_t, uint32_t, void*, uint32_t);
        if (!f(session, "remote_session_control") || !f(start, "remote_handle64_open") || !f(control, "remote_handle64_control") || !f(invoke, "remote_handle64_invoke") ||
            !f(alloc, "rpcmem_alloc") || !f(toFd, "rpcmem_to_fd") || !f(attach, "remote_register_buf") || !f(mmap, "fastrpc_mmap")) return say("the library lacks a call");
        struct { int domain, on; } unsignedPd{DOMAIN, 1};
        // Its generation (remote.h: get DSP info, the architecture). One that does not say is tried.
        int (*ask)(uint32_t, void*, uint32_t);
        struct { uint32_t domain, what, value; } arch{DOMAIN, 6, 0};
        const bool told = f(ask, "remote_handle_control") && !ask(2, &arch, sizeof arch);
        std::printf("npu: V%x\n", told ? arch.value & 0xff : 0);
        if (told && (arch.value & 0xff) < 0x73) return say("too old");
        never = false;
        session(2, &unsignedPd, sizeof unsignedPd);
        if (const int e = start("file:///libfgnpu_skel.so?fgdraw_skel_handle_invoke&_modver=1.0&_dom=cdsp", &handle)) return std::printf("npu: open 0x%x\n", e), false;
        struct { uint32_t on, us; } latency{1, 100};
        control(handle, 1, &latency, sizeof latency);
        args = {6, panel == 960 ? 3u | LOW : 3u, 0x707, 0};
        stateSize = size_t(panel == 960 ? 80 * 60 + 160 * 120 : 80 * 45 + 160 * 90) * 16;
        state = static_cast<uint8_t*>(alloc(25, 1, int(stateSize)));
        ctl = static_cast<Ctl*>(alloc(25, 1, PAGE));
        return state && ctl ? (std::memset(state, 0, stateSize), true) : say("no memory");
    }

    // Names a picture to the DSP, once.
    bool give(const Map& m) {
        if (given.count(m.fd)) return true;
        attach(m.p, int(m.size), m.fd);
        if (const int e = mmap(DOMAIN, m.fd, m.p, 0, m.size, 2)) return std::printf("npu: map 0x%x\n", e), false;
        return given[m.fd] = true;
    }

    // One picture by a call of its own, before start(). `fresh`: with nothing remembered.
    int once(const Map& a, const Map& b, const Map& o, bool fresh) {
        if (!give(a) || !give(b) || !give(o)) return 0x97;
        struct { Args a; int fd[3]; } q{args, {a.fd, b.fd, o.fd}};
        q.a.load = fresh;
        Stats st{};
        Arg g[3];
        g[0].buf = {&q, sizeof q}, g[1].buf = {state, fresh ? stateSize : 16}, g[2].buf = {&st, sizeof st};
        return invoke(handle, 6u << 24 | 2 << 16 | 1 << 8, g);
    }

    // From here on one call stays on the DSP and looks into shared memory for work: the way there costs next to nothing.
    bool start() {
        std::memset(static_cast<void*>(ctl), 0, PAGE);
        for (size_t i = 0; i < PAGE; i += 128) flush(reinterpret_cast<char*>(ctl) + i);
        if (mmap(DOMAIN, toFd(ctl), ctl, 0, PAGE, 2)) return say("shared memory");
        std::thread([this] {
            struct { Args a; int fd; } q{args, toFd(ctl)};
            Arg g[1];
            g[0].buf = {&q, sizeof q};
            const int64_t from = now();
            int e;
            while (!(e = invoke(handle, 7u << 24 | 1 << 16, g)) && !ctl->stop) {}  // it comes back every 3 s (skel.c)
            std::printf("npu: the program ended, 0x%x after %.1f s\n", unsigned(e), double(now() - from) / 1e9);
            ended = e ? e : 1;
        }).detach();
        return true;
    }

    // What lies between a and b, into o, turned as `way` says (share.h). `small`: b made small, or null. `both`: a is not the b of the last call. `working`: b is still being
    // drawn; top() and whole() then wait for the small one (without it, the upper half) and for all of it. 0: done.
    template <class Top, class Whole> int make(const Map& a, const Map& b, const Map& o, const Map* small, int way, bool both, bool working, Top top, Whole whole, uint32_t fault = 0) {
        sent = false;
        if (const int e = owes()) return whole(), e;
        if (!give(a) || !give(b) || !give(o) || (small && !give(*small))) return whole(), 0x97;
        if (both && working) whole(), working = false;
        ctl->look = small && !both ? small->fd : 0;
        ctl->both = both, ctl->way = uint32_t(way), ctl->fault = fault;
        ctl->fd[0] = a.fd, ctl->fd[1] = b.fd, ctl->fd[2] = o.fd;
        flush(&ctl->req);
        const uint32_t n = ctl->req + 1;
        ctl->whole = ctl->top = working ? n - 1 : n;
        ctl->req = n;
        flush(&ctl->req);
        began = asked = now(), sent = true;
        if (working) {
            top();
            began = now();
            ctl->top = n, flush(&ctl->req);
            whole();
            ctl->whole = n, flush(&ctl->req);
        }
        for (;;) {
            flush(&ctl->done);
            if (ctl->done == n) return ctl->rc;
            if (ended) return STUCK;
            const int64_t t = now() - asked;
            if (t > 30000000) return SLOW;
            usleep(t < 3500000 ? 500 : 30);
        }
    }

private:
    enum { DOMAIN = 3, PAGE = 4096 };
    union Arg { struct { void* p; size_t n; } buf; uint64_t handle; };
    int (*invoke)(uint64_t, uint32_t, Arg*) = nullptr;
    void* (*alloc)(int, uint32_t, int) = nullptr;
    int (*toFd)(void*) = nullptr;
    void (*attach)(void*, int, int) = nullptr;
    int (*mmap)(int, int, void*, int, size_t, int) = nullptr;
    uint64_t handle = 0;
    Args args{};
    uint8_t* state = nullptr;
    size_t stateSize = 0;
    Ctl* ctl = nullptr;
    std::map<int, bool> given;
    std::atomic<int> ended{0};
    int64_t asked = 0;

    static bool say(const char* why) { return std::printf("npu: %s\n", why ? why : "?"), false; }
    static void flush(volatile void* p) {
        __asm__ volatile("dc civac, %0\n dc civac, %1\n dsb sy" : : "r"(p), "r"(static_cast<volatile char*>(p) + 64) : "memory");
    }
    int owes() {
        flush(&ctl->done);
        if (ended) return STUCK;
        return ctl->done == ctl->req ? 0 : now() - asked > 150000000 ? STUCK : SLOW;
    }
};
}  // namespace
