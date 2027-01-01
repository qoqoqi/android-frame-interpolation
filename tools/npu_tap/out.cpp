#include <jni.h>
#include <dlfcn.h>
#include <poll.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/dma-buf.h>
#include <algorithm>
#include <deque>
#include <sys/resource.h>
#include <cmath>
#include <mutex>
#include <atomic>
#include <android/surface_control_jni.h>
#include "pace.hpp"
#include <sys/un.h>
#include <sys/stat.h>
#include <android/log.h>
#include "wire.hpp"
#include <linux/sync_file.h>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include <media/NdkImageReader.h>
#include <android/hardware_buffer_jni.h>
#include <android/native_window_jni.h>
#include "../p.h"
enum { W = 1920, H = 1080, N4 = W * H * 4, NS = (80 * 45 + 160 * 90) * 16 };
union Arg { struct { void* pv; size_t n; } buf; uint64_t h64; };
static int (*inv)(uint64_t, uint32_t, Arg*); static void* (*ra)(int, uint32_t, int); static void (*rb)(void*, int, int); static uint64_t h; static Args ar; static Stats st; static uint8_t *S_, *D_, *O;
static AImageReader* reader; static int bell; static volatile bool stop; static std::thread th; static int engine, check, mode; static std::string dir;
static double now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void rd(const char* n, void* p, size_t k) { std::string s = dir + "/" + n; FILE* f = fopen(s.c_str(), "rb"); if (!f || fread(p, 1, k, f) != k) { printf("read %s\n", n); fflush(stdout); _exit(1); } fclose(f); }
static bool dsp() { std::string p = dir + ";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/vendor/dsp"; setenv("ADSP_LIBRARY_PATH", p.c_str(), 1); setenv("DSP_LIBRARY_PATH", p.c_str(), 1);
  void* l = dlopen("libcdsprpc.so", 2); if (!l) return printf("%s\n", dlerror()), false;
  auto sc = (int (*)(uint32_t, void*, uint32_t))dlsym(l, "remote_session_control"); auto op = (int (*)(const char*, uint64_t*))dlsym(l, "remote_handle64_open"); auto ct = (int (*)(uint64_t, uint32_t, void*, uint32_t))dlsym(l, "remote_handle64_control");
  *(void**)&inv = dlsym(l, "remote_handle64_invoke"); *(void**)&ra = dlsym(l, "rpcmem_alloc"); *(void**)&rb = dlsym(l, "remote_register_buf");
  struct { int d, e; } u = {3, 1}; sc(2, &u, sizeof u); int r = op("file:///libfgdraw_skel.so?fgdraw_skel_handle_invoke&_modver=1.0&_dom=cdsp", &h); if (r) return printf("open 0x%x\n", r), false;
  struct { uint32_t e, l; } q = {getenv("POLL") ? 3u : 1u, getenv("POLL") ? uint32_t(atoi(getenv("POLL"))) : 100u}; ct(h, 1, &q, sizeof q); S_ = (uint8_t*)ra(25, 1, NS); D_ = (uint8_t*)ra(25, 1, 4096); O = (uint8_t*)ra(25, 1, N4); rd("d/s7.bin", S_, NS); ar.threads = 6; ar.flags = 3; ar.vote = 0x707; return true; }
static int go3(void* a, void* b, void* O) { Arg g[7]; g[0].buf = {&ar, sizeof ar}; g[1].buf = {a, N4}; g[2].buf = {b, N4}; g[3].buf = {S_, size_t(ar.load ? NS : 16)}; g[4].buf = {O, N4}; g[5].buf = {&st, sizeof st}; g[6].buf = {D_, 16}; return inv(h, 3u << 24 | 4 << 16 | 3 << 8, g); }
struct Map { uint8_t* p; int fd; uint32_t stride; };
static std::map<AHardwareBuffer*, Map> maps;
static Map& get(AHardwareBuffer* b) { auto i = maps.find(b); if (i != maps.end()) return i->second; struct Nh { int version, fds, ints, data[]; };
  static auto f = (const Nh* (*)(const AHardwareBuffer*))dlsym(dlopen("libnativewindow.so", 2), "AHardwareBuffer_getNativeHandle"); const Nh* n = f(b); AHardwareBuffer_Desc d; AHardwareBuffer_describe(b, &d); off_t z = lseek(n->data[0], 0, SEEK_END);
  void* p = mmap(nullptr, z, PROT_READ | PROT_WRITE, MAP_SHARED, n->data[0], 0); if (maps.empty()) printf("buffer %ux%u stride %u usage 0x%llx bytes %lld (linear needs %d) map %s\n", d.width, d.height, d.stride, (unsigned long long)d.usage, (long long)z, d.stride * H * 4, p == MAP_FAILED ? "failed" : "ok");
  if (p != MAP_FAILED && inv) rb(p, int(z), n->data[0]); AHardwareBuffer_acquire(b); return maps[b] = Map{p == MAP_FAILED ? nullptr : (uint8_t*)p, n->data[0], d.stride}; }
static void sy(int fd, uint64_t f) { dma_buf_sync s{f | DMA_BUF_SYNC_READ}; ioctl(fd, DMA_BUF_IOCTL_SYNC, &s); }

enum { OS = 1088, NR = OS * W * 4 };
static int go5(void* a, void* b, void* rm, void* rbuf) { Arg g[7]; g[0].buf = {&ar, sizeof ar}; g[1].buf = {a, N4}; g[2].buf = {b, N4}; g[3].buf = {S_, size_t(ar.load ? NS : 16)}; g[4].buf = {rm, NR}; g[5].buf = {&st, sizeof st}; g[6].buf = {rbuf, NR}; return inv(h, 5u << 24 | 4 << 16 | 3 << 8, g); }
static int64_t lead = getenv("LEAD") ? int64_t(atof(getenv("LEAD")) * 1e6) : 4166667; // Pictures mapped once on the DSP and named by fd (method 6)
static const bool own = getenv("MAP"); static int (*mm)(int, int, void*, int, size_t, int); static std::map<int, bool> there;
static int go6(Map& a, Map& b, Map& o) { if (!mm) *(void**)&mm = dlsym(dlopen("libcdsprpc.so", 2), "fastrpc_mmap"); for (Map* m : {&a, &b, &o}) if (!there[m->fd]) { const int e = mm(3, m->fd, m->p, 0, size_t(lseek(m->fd, 0, SEEK_END)), 2); if (e) { printf("map 0x%x\n", e); _exit(9); } there[m->fd] = true; }
  struct { Args a; int fd[3]; } q{ar, {a.fd, b.fd, o.fd}}; Arg g[3]; g[0].buf = {&q, sizeof q}; g[1].buf = {S_, size_t(ar.load ? NS : 16)}; g[2].buf = {&st, sizeof st}; return inv(h, 6u << 24 | 2 << 16 | 1 << 8, g); }
static inline void civac(volatile void *p) { __asm__ volatile("dc civac, %0\n dc civac, %1\n dsb sy" : : "r"(p), "r"((char *)p + 64) : "memory"); }
static Ctl* ctl; static std::thread worker; static volatile int wrc; static const bool work = getenv("WORK");
static void wstart() { auto tofd = (int (*)(void*))dlsym(dlopen("libcdsprpc.so", 2), "rpcmem_to_fd"); ctl = (Ctl*)ra(25, 1, 4096); memset((void*)ctl, 0, 4096); for (int i = 0; i < 4096; i += 128) civac((char*)ctl + i); if (mm(3, tofd(ctl), ctl, 0, 4096, 2)) _exit(9); worker = std::thread([tofd] { struct { Args a; int fd; } q{ar, tofd(ctl)}; Arg g[1]; g[0].buf = {&q, sizeof q}; wrc = inv(h, 7u << 24 | 1 << 16, g); }); }
static void mapIn(Map& m) { if (!there[m.fd]) { if (mm(3, m.fd, m.p, 0, size_t(lseek(m.fd, 0, SEEK_END)), 2)) _exit(9); there[m.fd] = true; } }
static int go7(Map& a, Map& b, Map& o) { for (Map* m : {&a, &b, &o}) mapIn(*m); ctl->fd[0] = a.fd; ctl->fd[1] = b.fd; ctl->fd[2] = o.fd; civac(&ctl->req); const uint32_t n = ctl->req + 1; ctl->req = n; civac(&ctl->req); const double t0 = now(); for (;;) { civac(&ctl->done); if (ctl->done == n) return ctl->rc; if (wrc || now() - t0 > 200) return 0x99; usleep(now() - t0 < 7 ? 500 : 30); } }
static ASurfaceControl* asc; static int turned; static double delay; static std::mutex mu; enum { K = 6 }; static AHardwareBuffer *M[K], *R[K]; static int64_t nns() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ll + t.tv_nsec; }
struct Shot { int64_t arrive, want, sent; int mid, lead; uint64_t seq; int64_t drawn; }; static int64_t drawnNow; struct Got { Shot s; int64_t at, latch; }; static Pace pace; static int curLead; static std::vector<Got> got; static std::atomic<int64_t> phase{0};
static int64_t when(int fd) { if (fd < 0) return 0; pollfd p{fd, POLLIN, 0}; poll(&p, 1, 200); sync_fence_info fi[4]{}; sync_file_info i{}; i.num_fences = 4; i.sync_fence_info = __u64(fi); int64_t t = 0; if (!ioctl(fd, SYNC_IOC_FILE_INFO, &i)) for (unsigned k = 0; k < i.num_fences && k < 4; k++) t = std::max<int64_t>(t, fi[k].timestamp_ns); close(fd); return t; }
static void shown(void* c, ASurfaceTransactionStats* s) { Shot* q = (Shot*)c; int64_t t = when(ASurfaceTransactionStats_getPresentFenceFd(s)); int f = ASurfaceTransactionStats_getPreviousReleaseFenceFd(s, asc); if (f >= 0) close(f); if (t) phase = t; { std::lock_guard<std::mutex> l(mu); got.push_back({*q, t, ASurfaceTransactionStats_getLatchTime(s)}); } delete q; }
// A fence the CPU signals when the NPU is done: the GPU driver's own timeline object (public interface, no root).
struct TlCreate { uint64_t seq; uint32_t id, pad; }; struct TlVal { uint64_t seq; uint32_t id, pad; }; struct TlSignal { uint64_t list; uint32_t count, size; }; struct TlFence { uint64_t seq; uint32_t id; int fd; };
static int kg = -1; static uint32_t tl; static uint64_t tseq; static const bool early = getenv("EARLY"); static std::vector<int64_t> sig;
static void tlOpen() { kg = open("/dev/kgsl-3d0", O_RDWR | O_CLOEXEC); TlCreate c{}; if (kg < 0 || ioctl(kg, _IOWR(9, 0x58, TlCreate), &c)) { printf("timeline: %s\n", strerror(errno)); _exit(8); } tl = c.id; }
static int tlFence(uint64_t v) { TlFence f{v, tl, -1}; if (ioctl(kg, _IOWR(9, 0x5C, TlFence), &f)) { printf("timeline fence: %s\n", strerror(errno)); _exit(8); } return f.fd; }
static void tlSignal(uint64_t v) { TlVal x{v, tl, 0}; TlSignal g{uint64_t(&x), 1, sizeof x}; if (ioctl(kg, _IOW(9, 0x5B, TlSignal), &g)) { printf("timeline signal: %s\n", strerror(errno)); _exit(8); } }
static void send(AHardwareBuffer* b, int64_t arrive, int64_t want, int mid, int fence = -1) { ASurfaceTransaction* t = ASurfaceTransaction_create(); ASurfaceTransaction_setBuffer(t, asc, b, fence); ARect src = turned ? ARect{0, 0, H, W} : ARect{0, 0, W, H}, dst{0, 0, W, H}; static bool placed; if (!early || !placed) ASurfaceTransaction_setGeometry(t, asc, src, dst, turned ? ANATIVEWINDOW_TRANSFORM_ROTATE_270 : 0); placed = true; ASurfaceTransaction_setDesiredPresentTime(t, want - lead); ASurfaceTransaction_setOnComplete(t, new Shot{arrive, want, nns(), mid, curLead, mid ? tseq : 0, drawnNow}, shown); ASurfaceTransaction_apply(t); ASurfaceTransaction_delete(t); }
static void verify(Map& b, Map& r) { std::vector<uint32_t> s(W * H), d(OS * W); sy(b.fd, DMA_BUF_SYNC_START); memcpy(s.data(), b.p, N4); sy(b.fd, DMA_BUF_SYNC_END); sy(r.fd, DMA_BUF_SYNC_START); memcpy(d.data(), r.p, NR); sy(r.fd, DMA_BUF_SYNC_END); size_t bad = 0; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) bad += s[y * W + x] != d[size_t(x) * OS + H - 1 - y]; printf("turned picture: %zu wrong pixels, stride %u\n", bad, r.stride); }
static int64_t margin = 10100000, after = int64_t((getenv("AFTER") ? atof(getenv("AFTER")) : 3) * 1e6); static std::deque<int64_t> ends; static bool ahead = false;
#include "tap.inc"
static void loop() { const int pr = setpriority(PRIO_PROCESS, 0, -10); printf("priority %d\n", pr); std::deque<AImage*> q; Map* last = nullptr; int skipped = 0, n = 0, err = 0, drop = 0, resync = 0; bool loaded = false; int64_t next = 0; std::vector<double> en, tu, wa; const int64_t V = 8333333;
  while (!stop) { AImage *im = nullptr, *t; int fd = -1, f; AHardwareBuffer* b = nullptr; int64_t ta = 0; if (tapped) { if (!tapNext(&b, &ta, &drop)) continue; } else { pollfd p{bell, POLLIN, 0}; if (poll(&p, 1, 100) < 1) continue; uint64_t x; read(bell, &x, 8); }
    if (!tapped) { while (AImageReader_acquireNextImageAsync(reader, &t, &f) == AMEDIA_OK) { if (im) { AImage_delete(im); if (fd >= 0) close(fd); drop++; } im = t; fd = f; } if (!im) continue; }
    if (fd >= 0) { pollfd z{fd, POLLIN, 0}; poll(&z, 1, 1000); close(fd); } const int64_t tn = nns(); if (im) { AImage_getTimestamp(im, &ta); AImage_getHardwareBuffer(im, &b); } wa.push_back((tn - ta) / 1e6); Map& m = get(b); drawnNow = stamp(m); const int k = n++ % K; if (im) q.push_back(im); if (q.size() > 5) { AImage_delete(q.front()); q.pop_front(); } if (!last) { last = &m; continue; }
    const auto draw = [&] { ar.load = !loaded; loaded = true; const double t0 = now(); err += (turned ? go5(last->p, m.p, get(M[k]).p, get(R[k]).p) : ctl ? go7(*last, m, get(M[k])) : own ? go6(*last, m, get(M[k])) : go3(last->p, m.p, get(M[k]).p)) != 0; ar.load = 0; en.push_back(now() - t0); tu.push_back(st.tm[7] / 19200.); if (check && n >= 40 && n % 25 == 0 && n <= 140) { const std::string i = std::to_string(n / 25); dump(("a" + i).c_str(), *last); dump(("b" + i).c_str(), m); dump(("m" + i).c_str(), get(M[k])); }  };
    const bool nowAhead = ahead; if (early && !loaded) { draw(); last = &m; if (work && !ctl) wstart(); continue; } if (!nowAhead) { draw(); last = &m; }
    if (work && !ctl) wstart();
    const int64_t ph = phase;
    if (delay < 0) { static size_t seen = 0; static int64_t lastReal = 0; if (!pace.ups && !pace.downs && n < 3) pace.set(int(-delay) / 10, int(-delay) % 10);
      { std::lock_guard<std::mutex> l(mu); for (; seen < got.size(); seen++) { const Got& g = got[seen]; if (g.s.mid && seen > 20) pace.frame(g.at ? g.at : g.s.want, g.s.lead, !g.at || g.at > g.s.want + V / 2); } }
      curLead = pace.lead; int64_t w = ta + pace.lead * V; if (ph) w = ph + int64_t(floor(double(w - ph) / double(V) + .5)) * V;
      // The tap's stamps are the app's own and waver: the first refresh with enough room, and the rhythm of the picture before is kept as long as it has that room
      static int64_t room = 23000000, pw = 0, pt = 0; static std::deque<int64_t> spent; static std::deque<bool> missed; static size_t heard = 0; if (tapped) { std::lock_guard<std::mutex> l(mu); for (; heard < got.size(); heard++) if (got[heard].s.mid) { { const Got& g = got[heard]; const bool slow = !g.at || g.at > g.s.want + V / 2; missed.push_back(slow && (g.s.seq >= sig.size() || !sig[g.s.seq] || g.s.want - sig[g.s.seq] > 6000000)); static int row = 0, offs = 0; static size_t offAt = 0; if (nowAhead && offAt && heard - offAt > (size_t(150) << std::min(offs, 5))) { offAt = 0; after = 3000000; row = 0; printf("early hand-over tried again\n"); } if (nowAhead && after < 10100000) { row = missed.back() ? row + 1 : 0; if (row >= 3) { after = 10100000; offAt = heard; offs++; missed.clear(); printf("early hand-over refused three times running: off\n"); } } } if (missed.size() > 90) missed.pop_front(); } if (std::count(missed.begin(), missed.end(), true) > (nowAhead ? 9 : 3)) { if (nowAhead && after < 10100000) after = std::min<int64_t>(after + 2500000, 10100000); else { margin += 400000; if (nowAhead) after += 400000; } missed.clear(); } } if (tapped) { spent.push_back(nns() - ta); if (spent.size() > 120) spent.pop_front(); if (spent.size() >= 20) { std::vector<int64_t> z(spent.begin(), spent.end()); std::sort(z.begin(), z.end()); int64_t need = z[(z.size() - 1) * 90 / 100] + margin; if (nowAhead && ends.size() >= 20) { std::vector<int64_t> y(ends.begin(), ends.end()); std::sort(y.begin(), y.end()); need = std::max(need, y[(y.size() - 1) * 90 / 100] + after); } else if (nowAhead) need = 24000000; room = need; } } if (tapped && ph) { const int64_t least = ta + room; w = ph + int64_t(ceil(double(least - ph) / double(V))) * V; const int64_t keep = pw + int64_t(floor(double(ta - pt) / double(V) + .5)) * V; static std::deque<int64_t> over; over.push_back(keep - least - V); if (over.size() > 60) over.pop_front(); int64_t sum = 0; for (int64_t z : over) sum += z; const bool earlier = over.size() == 60 && sum > 60 * 250000ll; if (earlier) over.clear(), w = ph + int64_t(floor(double(keep - V - ph) / double(V) + .5)) * V; else if (pw && ta - pt < 100000000 && keep > least - 1000000 && keep < least + V + 2500000) w = ph + int64_t(floor(double(keep - ph) / double(V) + .5)) * V; pw = w; pt = ta; } static std::deque<int64_t> gaps; static int64_t before = 0; if (before && ta - before < 100000000) { gaps.push_back(ta - before); if (gaps.size() > 30) gaps.pop_front(); } before = ta; int64_t half = V; if (gaps.size() >= 8) { std::vector<int64_t> z(gaps.begin(), gaps.end()); std::sort(z.begin(), z.end()); half = std::max<int64_t>(1, (z[z.size() / 2] / 2 + V / 2) / V) * V; } const bool mids = w > lastReal + V / 2; if (mids) { tseq++; send(M[k], ta, w, 1, nowAhead ? tlFence(tseq) : -1); } else skipped++; if (w + half > lastReal + V / 2) { send(turned ? R[k] : b, ta, w + half, 0); lastReal = w + half; } if (early && (half > V) != ahead) { ahead = half > V; spent.clear(); ends.clear(); missed.clear(); printf("early hand-over %s\n", ahead ? "on" : "off"); } if (nowAhead) { draw(); last = &m; ends.push_back(nns() - ta); if (ends.size() > 120) ends.pop_front(); if (mids) { tlSignal(tseq); std::lock_guard<std::mutex> l(mu); sig.resize(tseq + 1); sig[tseq] = nns(); } } continue; }
    int64_t want = next + 2 * V; const int64_t lo = tn + int64_t(delay * 1e6); if (!next || want < lo - V || want > lo + V + V / 2) { resync++; want = lo; if (ph) want = ph + (lo - ph + V - 1) / V * V; } else if (ph) want = ph + (want - ph + V / 2) / V * V; next = want;
    send(M[k], ta, want, 1); send(turned ? R[k] : b, ta, want + V, 0); }
  if (ctl) { ctl->stop = 1; civac(&ctl->req); worker.join(); printf("worker ended 0x%x\n", wrc); } usleep(150000); std::lock_guard<std::mutex> l(mu); std::sort(got.begin(), got.end(), [](const Got& a, const Got& b) { return a.at < b.at; }); auto Q = [](std::vector<double> v, double k) { if (v.empty()) return 0.; std::sort(v.begin(), v.end()); return v[size_t((v.size() - 1) * k)]; };
  for (const Got& g : got) if (g.at) printf("%c %lld %lld %lld %lld %lld %d %lld %lld\n", g.s.mid ? 'M' : 'R', (long long)g.s.arrive, (long long)g.at, (long long)g.s.want, (long long)g.s.sent, (long long)g.latch, g.s.lead, (long long)(g.s.seq && g.s.seq < sig.size() ? sig[g.s.seq] : 0), (long long)g.s.drawn); printf("pace lead %d ups %d downs %d skipped %d\n", pace.lead, pace.ups, pace.downs, skipped);
  std::vector<double> lm, lr; int even = 0, all = 0, late = 0, order = 0, none = 0; for (size_t i = 40; i < got.size(); i++) { const Got& g = got[i]; if (!g.at) { none++; continue; } (g.s.mid ? lm : lr).push_back((g.at - g.s.arrive) / 1e6); late += g.at > g.s.want + V / 2; const double d = (g.at - got[i - 1].at) / 1e6; all++; even += d > 7.3 && d < 9.4; order += g.s.mid == got[i - 1].s.mid; }
  printf("%s captures %d dropped %d NPU err %d | NPU p50 %.2f p95 %.2f (turning %.2f) | shown %zu, 8.3 ms steps %d/%d, late %d, out of turn %d, not shown %d, resync %d | stamp -> arrival %.1f p95 %.1f, made p50 %.1f p95 %.1f, real p50 %.1f p95 %.1f ms\n", turned ? "turn" : "land", n, drop, err, Q(en, .5), Q(en, .95), Q(tu, .5), got.size(), even, all, late, order, none, resync, Q(wa, .5), Q(wa, .95), Q(lm, .5), Q(lm, .95), Q(lr, .5), Q(lr, .95)); { int lost = 0, all = 0; for (const Got& g : got) all++, lost += !g.at; printf("lost (never on the panel) %d of %d\n", lost, all); } printf("margin %.1f ms\n", margin / 1e6); if (early) { int a = 0, c = 0; for (const Got& g : got) if (g.s.seq && g.s.seq < sig.size() && sig[g.s.seq] && g.at) { c++; a += g.latch < sig[g.s.seq]; } printf("taken before the NPU was done %d of %d, last room after %.1f\n", a, c, after / 1e6); } tapSay(); fflush(stdout); }
#define J(r, n) extern "C" JNIEXPORT r JNICALL Java_Out_##n
J(jobject, pic)(JNIEnv* e, jclass, jstring d) { dir = e->GetStringUTFChars(d, 0); std::vector<uint8_t> t(N4); rd("c/A.rgba", t.data(), N4); AHardwareBuffer_Desc q{W, H, 1, 1, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, 0, 0, 0}; AHardwareBuffer* b; if (AHardwareBuffer_allocate(&q, &b)) return nullptr; AHardwareBuffer_describe(b, &q); void* p; AHardwareBuffer_lock(b, AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, -1, nullptr, &p); for (int y = 0; y < H; y++) memcpy((uint8_t*)p + size_t(y) * q.stride * 4, &t[y * W * 4], W * 4); AHardwareBuffer_unlock(b, nullptr); return AHardwareBuffer_toHardwareBuffer(e, b); }
J(jobject, open)(JNIEnv* e, jclass, jstring d, jint tn, jdouble dl, jint c, jobject sc) { dir = e->GetStringUTFChars(d, 0); turned = tn; delay = dl; check = c; asc = ASurfaceControl_fromJava(e, sc); setvbuf(stdout, 0, _IOLBF, 0); if (!dsp()) _exit(3); const uint64_t use = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN;
  for (int i = 0; i < K; i++) for (auto* a : {M, R}) { AHardwareBuffer_Desc q{uint32_t(tn ? H : W), uint32_t(tn ? W : H), 1, 1, use | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, 0, 0, 0}; if (AHardwareBuffer_allocate(&q, &a[i])) _exit(6); Map& m = get(a[i]); if (m.stride != (tn ? OS : W)) { printf("stride %u\n", m.stride); _exit(7); } }
  if (AImageReader_newWithUsage(W, H, 1, use, 8, &reader)) _exit(4); bell = eventfd(0, EFD_NONBLOCK); if (early) tlOpen(); static AImageReader_ImageListener l{nullptr, [](void*, AImageReader*) { eventfd_write(bell, 1); }}; AImageReader_setImageListener(reader, &l); ANativeWindow* w; AImageReader_getWindow(reader, &w); tapped = getenv("TAP") != nullptr; if (tapped) { vkOpen(); tapOpen(atoi(getenv("TAP"))); } th = std::thread(loop); return ANativeWindow_toSurface(e, w); }
J(void, close)(JNIEnv*, jclass) { stop = true; th.join(); }
