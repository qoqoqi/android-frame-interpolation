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
  struct { uint32_t e, l; } q = {1, 100}; ct(h, 1, &q, sizeof q); S_ = (uint8_t*)ra(25, 1, NS); D_ = (uint8_t*)ra(25, 1, 4096); O = (uint8_t*)ra(25, 1, N4); rd("d/s7.bin", S_, NS); ar.threads = 6; ar.flags = 3; ar.vote = 0x707; return true; }
static int go3(void* a, void* b) { Arg g[7]; g[0].buf = {&ar, sizeof ar}; g[1].buf = {a, N4}; g[2].buf = {b, N4}; g[3].buf = {S_, size_t(ar.load ? NS : 16)}; g[4].buf = {O, N4}; g[5].buf = {&st, sizeof st}; g[6].buf = {D_, 16}; return inv(h, 3u << 24 | 4 << 16 | 3 << 8, g); }
struct Map { uint8_t* p; int fd; uint32_t stride; };
static std::map<AHardwareBuffer*, Map> maps;
static Map& get(AHardwareBuffer* b) { auto i = maps.find(b); if (i != maps.end()) return i->second; struct Nh { int version, fds, ints, data[]; };
  static auto f = (const Nh* (*)(const AHardwareBuffer*))dlsym(dlopen("libnativewindow.so", 2), "AHardwareBuffer_getNativeHandle"); const Nh* n = f(b); AHardwareBuffer_Desc d; AHardwareBuffer_describe(b, &d); off_t z = lseek(n->data[0], 0, SEEK_END);
  void* p = mmap(nullptr, z, PROT_READ | PROT_WRITE, MAP_SHARED, n->data[0], 0); if (maps.empty()) printf("buffer %ux%u stride %u usage 0x%llx bytes %lld (linear needs %d) map %s\n", d.width, d.height, d.stride, (unsigned long long)d.usage, (long long)z, d.stride * H * 4, p == MAP_FAILED ? "failed" : "ok");
  if (p != MAP_FAILED && inv) rb(p, int(z), n->data[0]); AHardwareBuffer_acquire(b); return maps[b] = Map{p == MAP_FAILED ? nullptr : (uint8_t*)p, n->data[0], d.stride}; }
static void sy(int fd, uint64_t f) { dma_buf_sync s{f | DMA_BUF_SYNC_READ}; ioctl(fd, DMA_BUF_IOCTL_SYNC, &s); }
static void test(Map& a, Map& b) { std::vector<uint8_t> t(N4); auto* ca = (uint8_t*)ra(25, 1, N4); auto* cb = (uint8_t*)ra(25, 1, N4); int k = 0;
  for (Map* m : {&a, &b}) { sy(m->fd, DMA_BUF_SYNC_START); uint8_t* c = k++ ? cb : ca; for (int y = 0; y < H; y++) memcpy(c + y * W * 4, m->p + size_t(y) * m->stride * 4, W * 4); sy(m->fd, DMA_BUF_SYNC_END);
    for (const char* n : {"c/A.rgba", "c/B.rgba"}) { rd(n, t.data(), N4); int mx = 0; size_t off = 0; double s = 0; for (size_t i = 0; i < N4; i++) if (i % 4 != 3) { int e = abs(int(t[i]) - c[i]); mx = std::max(mx, e); off += e > 0; s += e; } printf("  picture %d vs %s: mean error %.3f max %d, %.3f%% bytes differ\n", k, n, s / (W * H * 3), mx, off * 100. / (W * H * 3)); } }
  if (!engine) return; ar.load = 1; std::vector<uint8_t> o(N4); int r1 = go3(a.p, b.p); memcpy(o.data(), O, N4); memset(O, 7, N4); int r2 = go3(ca, cb); size_t bad = 0; for (size_t i = 0; i < N4; i++) bad += o[i] != O[i]; printf("  NPU from the mirror's own buffer vs from a CPU copy: rc 0x%x 0x%x, %zu bytes differ\n", r1, r2, bad); ar.load = 0; }
static void loop() { AImage* held = nullptr; Map* last = nullptr; int n = 0, drop = 0, late = 0, err = 0; bool loaded = false, done = false; std::vector<double> wf, en, tot;
  while (!stop) { pollfd p{bell, POLLIN, 0}; if (poll(&p, 1, 100) < 1) continue; uint64_t x; read(bell, &x, 8); AImage *im = nullptr, *t; int fd = -1, f; 
    while (AImageReader_acquireNextImageAsync(reader, &t, &f) == AMEDIA_OK) { if (im) { AImage_delete(im); if (fd >= 0) close(fd); drop++; } im = t; fd = f; } if (!im) continue;
    double t0 = now(); if (fd >= 0) { pollfd q{fd, POLLIN, 0}; poll(&q, 1, 1000); close(fd); } double t1 = now(); AHardwareBuffer* b; AImage_getHardwareBuffer(im, &b); Map& m = get(b); n++; wf.push_back(t1 - t0);
    if (last && m.p) { if (check && !done && n > 20) test(*last, m), done = true; if (engine) { ar.load = !loaded; loaded = true; err += go3(last->p, m.p) != 0; ar.load = 0; double t2 = now(); en.push_back(t2 - t1); tot.push_back(t2 - t0); late += t2 - t0 > 16.67; } }
    if (held) AImage_delete(held); held = im; last = &m; }
  auto q = [](std::vector<double>& v, double k) { if (v.empty()) return 0.; std::sort(v.begin(), v.end()); return v[size_t((v.size() - 1) * k)]; };
  printf("mirror %c frames %d dropped %d | wait for the capture p50 %.2f p95 %.2f", "plc"[mode], n, drop, q(wf, .5), q(wf, .95)); if (engine) printf(" | NPU p50 %.2f p95 %.2f | both p50 %.2f p95 %.2f max %.2f late %d err %d", q(en, .5), q(en, .95), q(tot, .5), q(tot, .95), q(tot, 1), late, err); printf(" | buffers %zu\n", maps.size()); fflush(stdout); }
extern "C" JNIEXPORT jobject JNICALL Java_Mir_pic(JNIEnv* e, jclass, jstring d, jint k) { dir = e->GetStringUTFChars(d, 0); std::vector<uint8_t> t(N4); rd(k ? "c/B.rgba" : "c/A.rgba", t.data(), N4); AHardwareBuffer_Desc q{W, H, 1, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, 0, 0, 0}; AHardwareBuffer* b; if (AHardwareBuffer_allocate(&q, &b)) return nullptr; AHardwareBuffer_describe(b, &q);
  void* p; AHardwareBuffer_lock(b, AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, -1, nullptr, &p); for (int y = 0; y < H; y++) memcpy((uint8_t*)p + size_t(y) * q.stride * 4, &t[y * W * 4], W * 4); AHardwareBuffer_unlock(b, nullptr); return AHardwareBuffer_toHardwareBuffer(e, b); }
extern "C" JNIEXPORT jobject JNICALL Java_Mir_open(JNIEnv* e, jclass, jstring, jint m, jint en, jint c) { mode = m; engine = en; check = c; setvbuf(stdout, 0, _IOLBF, 0); if (en && !dsp()) { fflush(stdout); _exit(3); }
  uint64_t use = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | (m == 0 ? AHARDWAREBUFFER_USAGE_VENDOR_0 : m == 2 ? AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN : 0); if (AImageReader_newWithUsage(W, H, AIMAGE_FORMAT_RGBA_8888, use, 6, &reader)) { puts("reader"); _exit(4); }
  bell = eventfd(0, EFD_NONBLOCK); static AImageReader_ImageListener l{nullptr, [](void*, AImageReader*) { eventfd_write(bell, 1); }}; AImageReader_setImageListener(reader, &l); ANativeWindow* w; AImageReader_getWindow(reader, &w); th = std::thread(loop); return ANativeWindow_toSurface(e, w); }
extern "C" JNIEXPORT void JNICALL Java_Mir_close(JNIEnv*, jclass) { stop = true; th.join(); }
