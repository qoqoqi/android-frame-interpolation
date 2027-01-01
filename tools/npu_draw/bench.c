// bench DIR check <n> <threads> <flags> | bench DIR time <pair> <threads> <flags> <vote> <hz> <s>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include "p.h"
typedef union { struct { void *pv; size_t n; } buf; uint64_t h64; } arg_t; static int (*inv)(uint64_t, uint32_t, arg_t *); static void *(*ra)(int, uint32_t, int);
enum { W = 1920, H = 1080, GW = 160, GH = 90, N4 = W * H * 4 }; static uint8_t *A, *B, *O; static int16_t *F; static uint64_t h; static Stats st; static Args ar;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int cmp(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
static void rd(char c, int k, void *p, size_t n) { char s[64]; snprintf(s, 64, "d/%c%d.bin", c, k); FILE *f = fopen(s, "rb"); if (!f || fread(p, 1, n, f) != n) { printf("read %s\n", s); exit(1); } fclose(f); }
static int cl(double v, int a, int b) { v = floor(v + .5); return v < a ? a : v > b ? b : v; }
static void pair(int k) { static float n[GW * GH * 4]; static uint8_t m[GW * GH * 4]; rd('a', k, A, N4); rd('b', k, B, N4); rd('n', k, n, sizeof n); rd('h', k, m, sizeof m);
  for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) { const float *q = n + (y * GW + x) * 4; const uint8_t *u = m + (y * GW + x) * 4; int16_t *d = F + y * 8 * GW + x; d[0] = cl(q[0] * 3 * 64, -16000, 16000); d[GW] = cl(q[1] * 3 * 64, -116 * 64, 116 * 64); d[2 * GW] = cl((q[2] - .05) * 32640, 0, 32640); d[3 * GW] = cl((q[3] + .05) * 32640, 0, 32640); for (int c = 0; c < 4; c++) d[(4 + c) * GW] = cl(u[c] * 128 / 255., 0, 128); } }
static float *S_, *D_; enum { NS = (80 * 45 + GW * GH) * 16, ND = 4 * (80 * 45 * 24 + GW * GH * 8) };
static int go3(uint8_t *a, uint8_t *b) { arg_t g[7] = {{{&ar, sizeof ar}}, {{a, N4}}, {{b, N4}}, {{S_, ar.load ? NS : 16}}, {{O, N4}}, {{&st, sizeof st}}, {{D_, ar.flags & 4 ? ND : 16}}}; return inv(h, 3u << 24 | 4 << 16 | 3 << 8, g); }
static int (*mm)(int, int, void *, int, size_t, int), (*tofd)(void *); static int own;  // FG_MAP=1: pictures mapped once, named by fd
#include <sys/ioctl.h>
#include <linux/dma-buf.h>
static void ss(void *p, int w, int end) { struct dma_buf_sync s = {(w ? DMA_BUF_SYNC_WRITE : DMA_BUF_SYNC_READ) | (end ? DMA_BUF_SYNC_END : DMA_BUF_SYNC_START)}; if (ioctl(tofd(p), DMA_BUF_IOCTL_SYNC, &s)) perror("sync"); }
static int go6(uint8_t *a, uint8_t *b) { struct { Args a; int fd[3]; } q = {ar, {tofd(a), tofd(b), tofd(O)}}; arg_t g[3] = {{{&q, sizeof q}}, {{S_, ar.load ? NS : 16}}, {{&st, sizeof st}}}; return inv(h, 6u << 24 | 2 << 16 | 1 << 8, g); }
#define go3(a, b) (own ? go6(a, b) : go3(a, b))
static inline void civac(volatile void *p) { __asm__ volatile("dc civac, %0\n dc civac, %1\n dsb sy" : : "r"(p), "r"((char *)p + 64) : "memory"); }
#include <pthread.h>
static Ctl *ctl; static pthread_t wt; static int wrc; static void *wrk(void *x) { struct { Args a; int fd; } q = {ar, tofd(ctl)}; q.a.load = 0; arg_t g[1] = {{{&q, sizeof q}}}; wrc = inv(h, 7u << 24 | 1 << 16, g); return 0; }
static void wstart(void) { ctl = ra(25, 1, 4096); memset((void *)ctl, 0, 4096); for (int i = 0; i < 4096; i += 128) civac((char *)ctl + i); int e = mm(3, tofd(ctl), ctl, 0, 4096, 2); if (e) printf("ctl map 0x%x\n", e); pthread_create(&wt, 0, wrk, 0); usleep(3000); }
static void wstop(void) { ctl->stop = 1; civac(&ctl->req); pthread_join(wt, 0); printf("worker ended rc 0x%x, naps %u\n", wrc, ctl->sleeps); }
static int go7(uint8_t *a, uint8_t *b) { ctl->fd[0] = tofd(a); ctl->fd[1] = tofd(b); ctl->fd[2] = tofd(O); civac(&ctl->req); const uint32_t n = ctl->req + 1; ctl->req = n; civac(&ctl->req); const double t0 = now(); for (;;) { civac(&ctl->done); if (ctl->done == n) return ctl->rc; if (wrc || now() - t0 > 200) return 0x99; usleep(now() - t0 < 8 ? 500 : 30); } }
static void tms(void) { static const char *n[] = {"look", "pyramid", "search", "range", "pick", "rest"}; for (int i = 0; i < 6; i++) printf(" %s %.2f", n[i], st.tm[i] / 19200.); printf(" cache %.2f", st.tm[7] / 19200.); printf(" | load %.2f cells %.2f draw %.2f\n", st.load / 19200., st.exp / 19200., st.draw / 19200.); }
static int go(void) { arg_t g[6] = {{{&ar, sizeof ar}}, {{A, N4}}, {{B, N4}}, {{F, GW * GH * 16}}, {{O, N4}}, {{&st, sizeof st}}}; return inv(h, 2u << 24 | 4 << 16 | 2 << 8, g); }
int main(int n, char **v) { char p[300]; setvbuf(stdout, 0, _IONBF, 0); snprintf(p, 300, "%s;/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/vendor/dsp", v[1]); setenv("ADSP_LIBRARY_PATH", p, 1); setenv("DSP_LIBRARY_PATH", p, 1); void *l = dlopen("libcdsprpc.so", 2); if (!l) return printf("%s\n", dlerror());
  int (*sc)(uint32_t, void *, uint32_t) = dlsym(l, "remote_session_control"), (*op)(const char *, uint64_t *) = dlsym(l, "remote_handle64_open"), (*ct)(uint64_t, uint32_t, void *, uint32_t) = dlsym(l, "remote_handle64_control"), (*cs)(uint64_t) = dlsym(l, "remote_handle64_close"); inv = dlsym(l, "remote_handle64_invoke"); ra = dlsym(l, "rpcmem_alloc");
  struct { int d, e; } u = {3, 1}; sc(2, &u, sizeof u); int r = op("file:///libfgdraw_skel.so?fgdraw_skel_handle_invoke&_modver=1.0&_dom=cdsp", &h); if (r) return printf("open 0x%x\n", r); struct { uint32_t e, l; } q = {1, 100}; if (getenv("FG_POLL")) q.e = 3, q.l = atoi(getenv("FG_POLL")); r = ct(h, 1, &q, sizeof q); if (r) printf("latency control 0x%x\n", r);
  A = ra(25, 1, N4); B = ra(25, 1, N4); O = ra(25, 1, N4); F = ra(25, 1, GW * GH * 16); int c = !strcmp(v[2], "check"); ar.threads = atoi(v[4]); ar.flags = atoi(v[5]); ar.vote = strtol(v[6], 0, 0);
  if (getenv("FG_MAP")) { own = 1; mm = dlsym(l, "fastrpc_mmap"); tofd = dlsym(l, "rpcmem_to_fd"); uint8_t *z[] = {A, B, O}; for (int i = 0; i < 3; i++) { int e = mm(3, tofd(z[i]), z[i], 0, N4, 2); if (e) return printf("map 0x%x\n", e); } }
  S_ = ra(25, 1, NS); D_ = ra(25, 1, ND);
  if (!strcmp(v[2], "full")) { for (int k = 0; k < atoi(v[3]); k++) { if (own) { ss(A, 1, 0); ss(B, 1, 0); } rd('a', k, A, N4); rd('b', k, B, N4); rd('s', k, S_, NS); if (own) { ss(A, 1, 1); ss(B, 1, 1); } ar.load = 1; double t = now(); r = go3(A, B); t = now() - t; printf("%d rc 0x%x wall %.2f dsp %.2f ms %.0f MHz cut %d border %u", k, r, t, st.ticks / 19200., st.cyc / (st.ticks / 19.2), st.cut, st.border); tms(); if (r) break;
      snprintf(p, 300, "d/o%d.bin", k); FILE *f = fopen(p, "wb"); if (own) ss(O, 0, 0); fwrite(O, 1, N4, f); if (own) ss(O, 0, 1); fclose(f); snprintf(p, 300, "d/w%d.bin", k); f = fopen(p, "wb"); fwrite(D_, 1, ND, f); fclose(f); } cs(h); return 0; }
  if (!strcmp(v[2], "empty")) { static double t[2000]; int i = 0; for (; i < 120; i++) { struct timespec z = {0, 15000000}; nanosleep(&z, 0); struct { Args a; int fd[3]; } q = {ar, {-1, -1, -1}}; arg_t g[3] = {{{&q, sizeof q}}, {{S_, 16}}, {{&st, sizeof st}}}; double a = now(); r = inv(h, 6u << 24 | 2 << 16 | 1 << 8, g); t[i] = now() - a; } qsort(t, i, 8, cmp); printf("empty call rc 0x%x p50 %.3f p95 %.3f ms\n", r, t[60], t[114]); cs(h); return 0; }
  if (!strcmp(v[2], "seq")) { static uint8_t *P[4]; for (int i = 0; i < 4; i++) { P[i] = ra(25, 1, N4); mm(3, tofd(P[i]), P[i], 0, N4, 2); ss(P[i], 1, 0); rd(i & 1 ? 'b' : 'a', 7 + i / 2, P[i], N4); ss(P[i], 1, 1); } rd('s', 7, S_, NS); ar.load = 1; r = go3(P[0], P[1]); ar.load = 0; if (getenv("FG_WORK")) wstart();
    for (int i = 1; i < 12 && !r; i++) { uint8_t *x = P[i % 4], *y = P[(i + 1) % 4]; r = ctl ? go7(x, y) : go3(x, y); snprintf(p, 300, "d/q%d.bin", i); FILE *f = fopen(p, "wb"); ss(O, 0, 0); fwrite(O, 1, N4, f); ss(O, 0, 1); fclose(f); } printf("seq rc 0x%x\n", r); if (ctl) wstop(); cs(h); return 0; }
  const int full = !strcmp(v[2], "ftime"); if (full) { int k = atoi(v[3]); if (own) { ss(A, 1, 0); ss(B, 1, 0); } rd('a', k, A, N4); rd('b', k, B, N4); rd('s', k, S_, NS); if (own) { ss(A, 1, 1); ss(B, 1, 1); } ar.load = 1; if ((r = go3(A, B))) return printf("rc 0x%x\n", r); ar.load = 0; if (getenv("FG_WORK")) wstart(); }
  if (c) for (int k = 0; k < atoi(v[3]); k++) { pair(k); double t = now(); r = go(); t = now() - t; printf("%d rc 0x%x wall %.2f dsp %.2f ms (load %.2f cells %.2f draw %.2f prep %.2f) %.0f MHz threads %d units %x vote %d border %u vtcm %u trc %d\n", k, r, t, st.ticks / 19200., st.load / 19200., st.exp / 19200., st.draw / 19200., st.prep / 19200., st.cyc / (st.ticks / 19.2), st.threads, st.units, st.vote, st.border, st.vtcm, st.rc); if (r) break; snprintf(p, 300, "d/o%d.bin", k); FILE *f = fopen(p, "wb"); fwrite(O, 1, N4, f); fclose(f); }
  else { if (!full) pair(atoi(v[3])); double per = 1e3 / atof(v[7]), due = now(), end = due + atof(v[8]) * 1e3; static double t[20000], d[20000]; int i = 0, late = 0; double cpu = 0; while (now() < end && i < 20000) { double w = due - now(); if (w > 0) { struct timespec z = {0, (long)(w * 1e6)}; nanosleep(&z, 0); } double a = now(); if ((r = !full ? go() : ctl ? (i & 1 ? go7(A, B) : go7(B, A)) : i & 1 ? go3(A, B) : go3(B, A))) return printf("rc 0x%x\n", r); t[i] = now() - a; late += t[i] > per; d[i++] = st.ticks / 19200.; due += per; if (due < now()) due = now(); }
    if (ctl) wstop(); qsort(t, i, 8, cmp); qsort(d, i, 8, cmp); printf("pair %s threads %d flags %d vote %d: n %d wall p50 %.2f p95 %.2f max %.2f ms, dsp p50 %.2f, late %d, %.0f MHz load %.2f cells %.2f draw %.2f\n", v[3], st.threads, ar.flags, st.vote, i, t[i / 2], t[(int)(i * .95)], t[i - 1], d[i / 2], late, st.cyc / (st.ticks / 19.2), st.load / 19200., st.exp / 19200., st.draw / 19200.); if (full) tms(); }
  cs(h); return 0; }
