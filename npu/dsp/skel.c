// The interpolation for the compute DSP (Hexagon V73 and later, HVX): motion.h searches, this file draws
// (motion/shaders/mid.comp): both pictures moved along a smooth field and mixed, with its rules against broken places. docs/NPU.md.
// Built three times into one program (../build_dsp.py): PANEL is the height of the picture, ROOM the megabytes of VTCM. one.c picks.
// Called by ../dsp.hpp through one.c: method 6 makes one picture, method 7 stays and waits for work in shared memory (Ctl).
// Our own code. How a skel loads into an unsigned PD and the OS names: learned from lightforge-hvx (MIT).
#include <stddef.h>
#include <stdint.h>
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#include "share.h"
#ifndef PANEL
#define PANEL 1080
#endif
#ifndef ROOM
#define ROOM 6
#endif
#define LESS_ (PANEL == 960 ? 2 : 3)
#define EXPORT __attribute__((visibility("default")))
#define WEAK __attribute__((weak))
#define HID __attribute__((visibility("hidden")))
#define INL static inline __attribute__((always_inline))
typedef HVX_Vector V; typedef HVX_VectorPair VV; typedef HVX_VectorPred Q; typedef union { struct { void *pv; uint32_t n; } buf; uint64_t h64; } arg_t;
extern int qurt_hvx_lock(int) WEAK; extern int qurt_hvx_unlock(void) WEAK; extern int qurt_hvx_get_units(void) WEAK;
typedef struct { char name[16]; unsigned char part, aff; unsigned short prio; unsigned char asid, bus; unsigned short tt; unsigned stack; void *sp; unsigned char pad[96]; } qattr_t;
extern int qurt_thread_create(unsigned *, qattr_t *, void (*)(void *), void *) WEAK; extern int qurt_thread_join(unsigned, int *) WEAK; extern unsigned qurt_thread_get_id(void) WEAK; extern int qurt_thread_get_priority(unsigned) WEAK;
extern int HAP_power_set(void *, void *) WEAK;
WEAK HID void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
WEAK HID void *memset(void *d, int c, size_t n) { unsigned char *a = d; while (n--) *a++ = (unsigned char)c; return d; }
WEAK HID unsigned __hexagon_udivsi3(unsigned n, unsigned d) { unsigned q = 0, r = 0; for (int i = 31; i >= 0; i--) { r = (r << 1) | ((n >> i) & 1); if (r >= d) { r -= d; q |= 1u << i; } } return q; }
WEAK HID int __hexagon_divsi3(int n, int d) { unsigned q = __hexagon_udivsi3(n < 0 ? -n : n, d < 0 ? -d : d); return (n < 0) != (d < 0) ? -(int)q : (int)q; }
INL uint64_t pcycle(void) { uint64_t v; __asm__ volatile("%0 = upcycle" : "=r"(v)); return v; }
INL uint64_t utimer(void) { uint64_t v; __asm__ volatile("%0 = utimer" : "=r"(v)); return v; }
typedef struct { uint64_t o[32]; } cres;
#define CR(r, n, a) extern r HAP_compute_res_##n a WEAK; extern r compute_resource_##n a WEAK;
CR(int, attr_init, (cres *)) CR(int, attr_set_serialize, (cres *, unsigned char)) CR(int, attr_set_vtcm_param, (cres *, unsigned, unsigned char)) CR(unsigned, acquire, (cres *, unsigned)) CR(void *, attr_get_vtcm_ptr, (cres *)) CR(int, release, (unsigned))
#define PK(n) (HAP_compute_res_##n ? HAP_compute_res_##n : compute_resource_##n)
static unsigned g_ctx; static uint8_t *g_v;

// With 8 MB of VTCM (Odin3, Retroid Pocket Nova) 6 are taken. With 4 (Retroid Pocket Duo) the rings hold 232 lines instead of 256, vectors
// may be 108 lines long instead of 116, and what no gather reads lies in ordinary memory. NT: threads at most, run() asks how many there are.
// PANEL 960 is 1280x960 (Nova). The search works at half that size instead of a third, 640x480, which keeps its rows as they are;
// its fields need more room than the rings, and lie over what only the drawing uses. There is none for 4 MB.
#if PANEL == 960
enum { RING = 256, MAXV = 116, NT = 6, VTCM = 6 << 20, AREA = 5 << 20 };
#define AT_LINE(y) ((y) & (RING - 1))
#define OVER_PACKED 1
#elif ROOM >= 6
enum { RING = 256, MAXV = 116, NT = 6, VTCM = 6 << 20 };
#define AT_LINE(y) ((y) & (RING - 1))
#else
#define SMALL 1
#define OVER_PACKED 1
enum { RING = 232, MAXV = 108, NT = 4, VTCM = 4 << 20 };
#define AT_LINE(y) ((unsigned)(y) % RING)
#endif
#if PANEL == 960
enum { W = 1280, H = 960, LESS = 2 };  // LESS: how much smaller the search's pictures are
#else
enum { W = 1920, H = 1080, LESS = 3 };
#endif
enum { CELL = 4 * LESS, GW = W / CELL, GH = H / CELL, B64 = W / 64, WV = W / 32, STACK = 128 * 1024 };  // WV: vectors in a row of pixels
enum { F_VX, F_VY, F_LO, F_HI, F_X, F_Y, F_Z, F_W, NF };  // vectors in 1/64 pixel; lowest and highest brightness * 128; the four of mix.comp, 0..128
#define RINGB (RING * 8192u)
#if PANEL != 960
#define AREA (2 * RINGB)
#endif
typedef struct { V L[NF][B64], R[NF][B64], M[NF][B64]; } Row;  // a row of cells for every pixel: the cell to the left, to the right, and between
static struct { const uint8_t *a, *b; const int16_t *f; uint8_t *o; int t, flags; volatile int next, cell; } J;
static uint8_t *ringA, *ringB; static int16_t *cells, *rec; static Row *rows; static V *scratch; static V *tabs; // VTCM
static uint8_t stacks[NT][STACK] __attribute__((aligned(128)));
static volatile int b_count, b_gen; static uint64_t g_load, g_draw, g_exp; static uint32_t g_border;  // only a hint: the threads add to it without a lock and it comes out about five times too low
static void barrier(void) { const int g = b_gen; if (__sync_add_and_fetch(&b_count, 1) == J.t) { b_count = 0; __sync_synchronize(); b_gen = g + 1; } else while (b_gen == g) __asm__ volatile("pause(#8)"); }
INL void l2(const void *p, unsigned w, unsigned h, unsigned s) { __asm__ volatile("l2fetch(%0,%1)" : : "r"(p), "r"(((uint64_t)s << 32) | (w << 16) | h)); }

#define VH(x) Q6_Vh_vsplat_R(x)
#define VB(x) Q6_Vb_vsplat_R(x)
INL V lerp7(V a, V b, V w) {  // a + (b - a) * w / 128, bytes, w 0..128 a byte
    const VV p = Q6_Wuh_vmpyacc_WuhVubVub(Q6_Wuh_vmpy_VubVub(a, Q6_Vb_vsub_VbVb(VB(128), w)), b, w); return Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(p), Q6_V_lo_W(p), 7); }
INL V lerp6(V a, V b, V w) { const VV p = Q6_Wuh_vmpyacc_WuhVubVub(Q6_Wuh_vmpy_VubVub(a, Q6_Vb_vsub_VbVb(VB(64), w)), b, w); return Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(p), Q6_V_lo_W(p), 6); }
INL VV four(V h) { const V b = Q6_Vb_vshuffe_VbVb(h, h); return Q6_W_vshuff_VVR(b, b, -2); }  // 64 halfwords to the four bytes of 64 pixels
INL V lerph(V a, V b, V w15) { return Q6_Vh_vadd_VhVh(a, Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vsub_VhVh(b, a), w15)); }
INL V sel(Q q, V a, V b) { return Q6_V_vmux_QVV(q, a, b); }
#ifdef SMALL  // where lines near line y lie in a ring: a whole number of rings off, then at most one more
INL V from(int y) { const int l = y > MAXV ? y - MAXV : 0; return VH(l - l % RING); }
INL V line_at(V v, V off) { const V m = Q6_Vh_vsub_VhVh(v, off); return Q6_Vuh_vmin_VuhVuh(m, Q6_Vh_vsub_VhVh(m, VH(RING))); }
#else
INL V from(int y) { return VH(RING - 1); }
INL V line_at(V v, V mask) { return Q6_V_vand_VV(v, mask); }
#endif

static struct { int16_t lo[NF][B64], hi[NF][B64]; } g_mm[3];  // of each row of cells: least and most of the vectors that 64 pixels in a row can get
static uint8_t g_rep[3][128] __attribute__((aligned(128)));  // vdelta controls: cell values to the 64 pixels that lie in them, for the three ways a vector can begin in a cell
static void expand(int r, Row *o, V *tmp, int k) {  // r -1..GH, clamped
    const int c = r < 0 ? 0 : r >= GH ? GH - 1 : r; const int16_t *src = cells + c * NF * 192;
    if (k < 2 || k == F_X || k == F_Y) { const int16_t *f = J.f + (c * NF + k) * GW; for (int i = 0; i < B64; i++) { int a = (i * 64 + CELL / 2) / CELL - 1, b = (i * 64 + 63 + CELL / 2) / CELL, l = 32767, h = -32768; if (a < 0) a = 0; if (b > GW - 1) b = GW - 1; for (; a <= b; a++) { const int v = f[a]; if (v < l) l = v; if (v > h) h = v; } g_mm[o - rows].lo[k][i] = l; g_mm[o - rows].hi[k][i] = h; } }
    for (int i = 0; i < B64; i++) { const int16_t *p = src + k * 192 + (i * 64 + CELL / 2) / CELL; const V c_ = *(const V *)g_rep[i % 3], a = Q6_V_vdelta_VV(*(const HVX_UVector *)p, c_), b = Q6_V_vdelta_VV(*(const HVX_UVector *)(p + 1), c_); o->L[k][i] = a; o->R[k][i] = b; o->M[k][i] = lerph(a, b, tabs[B64 + i]); } }

typedef struct { V fx, fy, out; } Pos;
INL Pos fetch(const uint8_t *ring, V vx, V vy, V px, int y, V *t) {  // 64 pixels, the four around each: t[0..7]
    const V z = Q6_V_vzero(), mw = VH(W - 1), mh = VH(H - 1); Pos p; const V dx = Q6_Vh_vadd_VhVh(px, Q6_Vh_vasr_VhR(vx, 6)), dy = Q6_Vh_vadd_VhVh(VH(y), Q6_Vh_vasr_VhR(vy, 6)), one = VH(1), m63 = VH(63);
    p.fx = Q6_V_vand_VV(vx, m63); p.fy = Q6_V_vand_VV(vy, m63);
    const V ox = Q6_Vh_vadd_VhVh(px, Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(vx, VH(32)), 6)), oy = Q6_Vh_vadd_VhVh(VH(y), Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(vy, VH(32)), 6));
    Q q = Q6_Q_vcmp_gt_VhVh(z, ox); q = Q6_Q_vcmp_gtor_QVhVh(q, ox, mw); q = Q6_Q_vcmp_gtor_QVhVh(q, z, oy); q = Q6_Q_vcmp_gtor_QVhVh(q, oy, mh); p.out = Q6_V_vand_QR(q, -1);
#define CL(v, m) Q6_Vh_vmin_VhVh(Q6_Vh_vmax_VhVh(v, z), m)
    const V x0 = CL(dx, mw), x1 = CL(Q6_Vh_vadd_VhVh(dx, one), mw), r = from(y), y0 = line_at(CL(dy, mh), r), y1 = line_at(CL(Q6_Vh_vadd_VhVh(dy, one), mh), r);
    const VV X0 = Q6_Wuw_vunpack_Vuh(Q6_Vh_vasl_VhR(x0, 2)), X1 = Q6_Wuw_vunpack_Vuh(Q6_Vh_vasl_VhR(x1, 2)), Y0 = Q6_Wuw_vunpack_Vuh(y0), Y1 = Q6_Wuw_vunpack_Vuh(y1); const int mu = RINGB - 1, rt = (int)ring;
#define G(i, half) { const V a0 = Q6_V_##half##_W(X0), a1 = Q6_V_##half##_W(X1), b0 = Q6_Vw_vasl_VwR(Q6_V_##half##_W(Y0), 13), b1 = Q6_Vw_vasl_VwR(Q6_V_##half##_W(Y1), 13); \
    Q6_vgather_ARMVw(&t[i], rt, mu, Q6_V_vor_VV(a0, b0)); Q6_vgather_ARMVw(&t[i + 1], rt, mu, Q6_V_vor_VV(a1, b0)); Q6_vgather_ARMVw(&t[i + 2], rt, mu, Q6_V_vor_VV(a0, b1)); Q6_vgather_ARMVw(&t[i + 3], rt, mu, Q6_V_vor_VV(a1, b1)); }
    G(0, lo) G(4, hi) return p; }
// The same for vectors that stay inside the picture: nothing to hold back at the edges. halves: bit 0 the first 32 pixels, bit 1 the rest.
// An address is row * 8192 + x * 4; its two halfwords are made apart and put together for both halves at once.
INL void inner(const uint8_t *ring, V vx, V vy, V px, int y, V *t, int halves) {
    const V x = Q6_Vh_vasl_VhR(Q6_Vh_vadd_VhVh(px, Q6_Vh_vasr_VhR(vx, 6)), 2), yy = Q6_Vh_vadd_VhVh(VH(y), Q6_Vh_vasr_VhR(vy, 6)), k = from(y), y0 = line_at(yy, k), y1 = line_at(Q6_Vh_vadd_VhVh(yy, VH(1)), k), four_ = VH(4); const int mu = RINGB - 1, rt = (int)ring;
    const V l0 = Q6_V_vor_VV(x, Q6_Vh_vasl_VhR(y0, 13)), l1 = Q6_V_vor_VV(x, Q6_Vh_vasl_VhR(y1, 13)), h0 = Q6_Vuh_vlsr_VuhR(y0, 3), h1 = Q6_Vuh_vlsr_VuhR(y1, 3);
    const VV a = Q6_W_vshuff_VVR(h0, l0, -2), b = Q6_W_vshuff_VVR(h0, Q6_Vh_vadd_VhVh(l0, four_), -2), c = Q6_W_vshuff_VVR(h1, l1, -2), d = Q6_W_vshuff_VVR(h1, Q6_Vh_vadd_VhVh(l1, four_), -2);
    if (halves & 1) { Q6_vgather_ARMVw(&t[0], rt, mu, Q6_V_lo_W(a)); Q6_vgather_ARMVw(&t[1], rt, mu, Q6_V_lo_W(b)); Q6_vgather_ARMVw(&t[2], rt, mu, Q6_V_lo_W(c)); Q6_vgather_ARMVw(&t[3], rt, mu, Q6_V_lo_W(d)); }
    if (halves & 2) { Q6_vgather_ARMVw(&t[4], rt, mu, Q6_V_hi_W(a)); Q6_vgather_ARMVw(&t[5], rt, mu, Q6_V_hi_W(b)); Q6_vgather_ARMVw(&t[6], rt, mu, Q6_V_hi_W(c)); Q6_vgather_ARMVw(&t[7], rt, mu, Q6_V_hi_W(d)); } }
INL V blend4(const V *t, V x, V y) { return lerp6(lerp6(t[0], t[1], x), lerp6(t[2], t[3], x), y); }
INL VV blend(const V *t, V fx, V fy) { const VV X = four(fx), Y = four(fy); const V xl = Q6_V_lo_W(X), xh = Q6_V_hi_W(X);
    return Q6_W_vcombine_VV(lerp6(lerp6(t[4], t[5], xh), lerp6(t[6], t[7], xh), Q6_V_hi_W(Y)), lerp6(lerp6(t[0], t[1], xl), lerp6(t[2], t[3], xl), Q6_V_lo_W(Y))); }
#define LO Q6_V_lo_W
#define HI Q6_V_hi_W
INL V most(V d, V rep) { const V m = Q6_Vub_vmax_VubVub(Q6_Vub_vmax_VubVub(d, Q6_Vuw_vlsr_VuwR(d, 8)), Q6_Vuw_vlsr_VuwR(d, 16)); return Q6_V_vdelta_VV(m, rep); }
INL V luma(V l, V h) { const int k = (29 << 16) | (150 << 8) | 77; return Q6_Vh_vpacke_VwVw(Q6_Vuw_vlsr_VuwR(Q6_Vuw_vrmpy_VubRub(h, k), 1), Q6_Vuw_vlsr_VuwR(Q6_Vuw_vrmpy_VubRub(l, k), 1)); }

// The same four neighbours without gathers, where the whole-pixel part of 64 vectors has at most three values a direction (nx, ny: how many
// more than one): rows are read straight, and each pixel takes its own of the nine shifts.
INL VV even_(const uint8_t *ring, int x, int y, int lx, int nx, int ly, int ny, V vx, V vy) {
    const uint8_t *p[4]; for (int k = 0; k < 2 + ny; k++) { int r = y + ly + k; r = r < 0 ? 0 : r > H - 1 ? H - 1 : r; p[k] = ring + AT_LINE(r) * 8192 + (x + lx) * 4; }
    const V m63 = VH(63), o1 = Q6_V_vsplat_R(1), z = Q6_V_vzero(); const VV X = four(Q6_V_vand_VV(vx, m63)), Y = four(Q6_V_vand_VV(vy, m63)), DX = Q6_Ww_vunpack_Vh(Q6_Vh_vsub_VhVh(Q6_Vh_vasr_VhR(vx, 6), VH(lx))), DY = Q6_Ww_vunpack_Vh(Q6_Vh_vsub_VhVh(Q6_Vh_vasr_VhR(vy, 6), VH(ly))); V o[2];
    for (int h = 0; h < 2; h++) { const V dx = h ? HI(DX) : LO(DX), dy = h ? HI(DY) : LO(DY), wx = h ? HI(X) : LO(X), wy = h ? HI(Y) : LO(Y); const Q q1 = Q6_Q_vcmp_gt_VwVw(dx, z), q2 = Q6_Q_vcmp_gt_VwVw(dx, o1), r1 = Q6_Q_vcmp_gt_VwVw(dy, z), r2 = Q6_Q_vcmp_gt_VwVw(dy, o1); V c0[4], c1[4];
#define UL(k, m) (*(const HVX_UVector *)(p[k] + h * 128 + (m) * 4))
        for (int k = 0; k < 2 + ny; k++) { const V a = UL(k, 0), b = UL(k, 1); if (!nx) { c0[k] = a; c1[k] = b; } else { const V c = UL(k, 2); c0[k] = sel(q1, b, a); c1[k] = sel(q1, c, b); if (nx > 1) { c0[k] = sel(q2, c, c0[k]); c1[k] = sel(q2, UL(k, 3), c1[k]); } } }
        V t0 = c0[0], t1 = c1[0], t2 = c0[1], t3 = c1[1]; if (ny) { t0 = sel(r1, c0[1], t0); t1 = sel(r1, c1[1], t1); t2 = sel(r1, c0[2], t2); t3 = sel(r1, c1[2], t3); if (ny > 1) { t0 = sel(r2, c0[2], t0); t1 = sel(r2, c1[2], t1); t2 = sel(r2, c0[3], t2); t3 = sel(r2, c1[3], t3); } }
        o[h] = lerp6(lerp6(t0, t1, wx), lerp6(t2, t3, wx), wy); }
    return Q6_W_vcombine_VV(o[1], o[0]); }
INL VV even(const uint8_t *ring, int x, int y, const short *l, V vx, V vy) { const int nx = l[1], ny = l[3]; if (!(nx | ny)) return even_(ring, x, y, l[0], 0, l[2], 0, vx, vy); if (!ny) { if (nx == 1) return even_(ring, x, y, l[0], 1, l[2], 0, vx, vy); }
    else if (ny == 1) { if (!nx) return even_(ring, x, y, l[0], 0, l[2], 1, vx, vy); if (nx == 1) return even_(ring, x, y, l[0], 1, l[2], 1, vx, vy); } return even_(ring, x, y, l[0], 2, l[2], 2, vx, vy); }
INL V outside(V vx, V vy, V px, int y) { const V z = Q6_V_vzero(), ox = Q6_Vh_vadd_VhVh(px, Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(vx, VH(32)), 6)), oy = Q6_Vh_vadd_VhVh(VH(y), Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(vy, VH(32)), 6));
    Q q = Q6_Q_vcmp_gt_VhVh(z, ox); q = Q6_Q_vcmp_gtor_QVhVh(q, ox, VH(W - 1)); q = Q6_Q_vcmp_gtor_QVhVh(q, z, oy); q = Q6_Q_vcmp_gtor_QVhVh(q, oy, VH(H - 1)); return Q6_V_vand_QR(q, -1); }

// Beside a border where vectors lie apart a vector between them points at neither side and smears. MIX 4: the pictures of all four cells
// around are mixed there. 2: of the nearest and the next nearest, so nothing jumps where one cell ends. 1: the nearest alone.
#ifndef MIX
#define MIX 2
#endif
#if MIX < 4
typedef struct { V x, y, sx, sy, w, m; int halves; } Near;
INL int some(V m) { V a = Q6_V_vor_VV(m, Q6_V_vror_VR(m, 32)); a = Q6_V_vor_VV(a, Q6_V_vror_VR(a, 16)); a = Q6_V_vor_VV(a, Q6_V_vror_VR(a, 8)); a = Q6_V_vor_VV(a, Q6_V_vror_VR(a, 4)); return (Q6_R_vextract_VR(a, 0) ? 1 : 0) | (Q6_R_vextract_VR(a, 64) ? 2 : 0); }
static void nearest(const Row *r0, const Row *r1, int i, int ph, V wy, Near *o) {
    V mx[2], mn[2]; for (int k = 0; k < 2; k++) { const V a = r0->L[k][i], b = r0->R[k][i], c = r1->L[k][i], d = r1->R[k][i]; mx[k] = Q6_Vh_vmax_VhVh(Q6_Vh_vmax_VhVh(a, b), Q6_Vh_vmax_VhVh(c, d)); mn[k] = Q6_Vh_vmin_VhVh(Q6_Vh_vmin_VhVh(a, b), Q6_Vh_vmin_VhVh(c, d)); }
    Q q = Q6_Q_vcmp_gt_VhVh(Q6_Vh_vadd_VhVh_sat(Q6_Vh_vsub_VhVh_sat(mx[0], mn[0]), Q6_Vh_vsub_VhVh_sat(mx[1], mn[1])), VH(6 * LESS * 64)); q = Q6_Q_vcmp_gtand_QVhVh(q, lerph(r0->M[F_W][i], r1->M[F_W][i], wy), VH(6));
    o->m = Q6_V_vand_QR(q, -1); o->halves = some(o->m); if (!o->halves) return;
    const int low = ph * 2 + 1 >= CELL; const Row *n = low ? r1 : r0, *f = low ? r0 : r1; const V t = tabs[B64 + i], top = VH(32767); const Q right = Q6_Q_vcmp_gt_VhVh(t, VH(16384));
    const V wx = Q6_Vh_vmin_VhVh(t, Q6_Vh_vsub_VhVh(top, t)), wv = Q6_Vh_vmin_VhVh(wy, Q6_Vh_vsub_VhVh(top, wy)); const Q across = Q6_Q_vcmp_gt_VhVh(wx, wv); o->w = Q6_Vh_vasr_VhR(Q6_Vh_vmax_VhVh(wx, wv), 8);
#define PICK(K, N, S) o->N = sel(q, sel(right, n->R[K][i], n->L[K][i]), o->N); o->S = sel(across, sel(right, n->L[K][i], n->R[K][i]), sel(right, f->R[K][i], f->L[K][i]));
    PICK(F_VX, x, sx) PICK(F_VY, y, sy) }
#endif

#define RE(v) Q6_V_vor_VV(Q6_Vh_vasl_VhR(Q6_Vh_vasr_VhR(v, 5), 6), side)
static void draw(int y, const Row *r0, const Row *r1, V *s) {
    const int ph = (y + CELL / 2) % CELL; const V wy = VH((ph * 2 + 1) * 32768 / (2 * CELL)), rep = tabs[2 * B64 + 1], T1 = tabs[2 * B64], wy7 = VB((ph * 2 + 1) * 128 / (2 * CELL));
    const V *pa = (const V *)(ringA + AT_LINE(y) * 8192), *pb = (const V *)(ringB + AT_LINE(y) * 8192); V *out = (V *)(J.o + y * W * 4);
    Pos A[B64], B[B64]; const int flags = J.flags; const V side = Q6_Vh_vasl_VhR(Q6_V_vand_VV(tabs[2 * B64 + 2], VH(31)), 1); short L[B64][2][4]; uint8_t ev[B64][2], far[B64], in[B64];
    for (int i = 0; i < B64; i++) { int lo[2], hi[2]; for (int k = 0; k < 2; k++) { const int a = g_mm[r0 - rows].lo[k][i], b = g_mm[r1 - rows].lo[k][i], c = g_mm[r0 - rows].hi[k][i], d = g_mm[r1 - rows].hi[k][i]; lo[k] = a < b ? a : b; hi[k] = c > d ? c : d; }
        in[i] = 1; far[i] = hi[0] - lo[0] + hi[1] - lo[1] > 6 * 3 * 64;
        for (int p = 0; p < 2; p++) { const int lx = (p ? lo[0] : -hi[0]) >> 6, hx = (p ? hi[0] : -lo[0]) >> 6, ly = (p ? lo[1] : -hi[1]) >> 6, hy = (p ? hi[1] : -lo[1]) >> 6; L[i][p][0] = lx; L[i][p][1] = hx - lx; L[i][p][2] = ly; L[i][p][3] = hy - ly;
            if (i * 64 + lx < 0 || i * 64 + 64 + hx > W - 1 || y + ly < 0 || y + hy + 1 > H - 1) in[i] = 0; ev[i][p] = hx - lx < 3 && hy - ly < 3 && i * 64 + lx >= 0 && i * 64 + 64 + hx <= W + 31; } }
#if MIX < 4
#define VEC(F, K) (nr[i].halves ? nr[i].K : lerph(r0->M[F][i], r1->M[F][i], wy))
    Near nr[B64]; for (int i = 0; i < B64; i++) { nr[i].halves = 0; if ((flags & 1) && far[i]) { nr[i].x = lerph(r0->M[F_VX][i], r1->M[F_VX][i], wy); nr[i].y = lerph(r0->M[F_VY][i], r1->M[F_VY][i], wy); nearest(r0, r1, i, ph, wy, &nr[i]); } }
#else
#define VEC(F, K) lerph(r0->M[F][i], r1->M[F][i], wy)
#endif
    for (int i = 0; i < B64; i++) { if (ev[i][0] && ev[i][1]) continue; const V px = Q6_Vh_vadd_VhVh(tabs[2 * B64 + 2], VH(i * 64)), vx = VEC(F_VX, x), vy = VEC(F_VY, y), z = Q6_V_vzero();
        if (in[i]) { const V nx = Q6_Vh_vsub_VhVh(z, vx), ny = Q6_Vh_vsub_VhVh(z, vy), m63 = VH(63); if (!ev[i][0]) { inner(ringA, nx, ny, px, y, s + 16 * i, 3); A[i].fx = Q6_V_vand_VV(nx, m63); A[i].fy = Q6_V_vand_VV(ny, m63); } if (!ev[i][1]) { inner(ringB, vx, vy, px, y, s + 16 * i + 8, 3); B[i].fx = Q6_V_vand_VV(vx, m63); B[i].fy = Q6_V_vand_VV(vy, m63); } continue; }
        if (!ev[i][0]) A[i] = fetch(ringA, Q6_Vh_vsub_VhVh(z, vx), Q6_Vh_vsub_VhVh(z, vy), px, y, s + 16 * i); if (!ev[i][1]) B[i] = fetch(ringB, vx, vy, px, y, s + 16 * i + 8); }
    for (int i = 0; i < B64; i++) {
        VV wa, wb; V oa, ob; { const V px = Q6_Vh_vadd_VhVh(tabs[2 * B64 + 2], VH(i * 64)), vx = VEC(F_VX, x), vy = VEC(F_VY, y), z = Q6_V_vzero(), nx = Q6_Vh_vsub_VhVh(z, vx), ny = Q6_Vh_vsub_VhVh(z, vy); const short *l = L[i][0];
            if (ev[i][0]) { wa = even(ringA, i * 64, y, l, nx, ny); if (!in[i]) oa = outside(nx, ny, px, y); } else { wa = blend(s + 16 * i, A[i].fx, A[i].fy); oa = A[i].out; } l += 4;
            if (ev[i][1]) { wb = even(ringB, i * 64, y, l, vx, vy); if (!in[i]) ob = outside(vx, vy, px, y); } else { wb = blend(s + 16 * i + 8, B[i].fx, B[i].fy); ob = B[i].out; } }
#define HW(k) lerph(r0->M[k][i], r1->M[k][i], wy)
#if MIX == 2
        if (nr[i].halves) { const V px = Q6_Vh_vadd_VhVh(tabs[2 * B64 + 2], VH(i * 64)), z = Q6_V_vzero(), m63 = VH(63), vx = nr[i].sx, vy = nr[i].sy, nx = Q6_Vh_vsub_VhVh(z, vx), ny = Q6_Vh_vsub_VhVh(z, vy); V *c = s + 16 * B64; const int halves = nr[i].halves; g_border++;
            if (in[i]) { inner(ringA, nx, ny, px, y, c, halves); inner(ringB, vx, vy, px, y, c + 8, halves); } else { fetch(ringA, nx, ny, px, y, c); fetch(ringB, vx, vy, px, y, c + 8); }
            const VV w = four(Q6_V_vand_VV(nr[i].w, nr[i].m)), ax = four(Q6_V_vand_VV(nx, m63)), ay = four(Q6_V_vand_VV(ny, m63)), bx = four(Q6_V_vand_VV(vx, m63)), by = four(Q6_V_vand_VV(vy, m63)); V al = LO(wa), ah = HI(wa), bl = LO(wb), bh = HI(wb);
            if (halves & 1) { al = lerp7(al, blend4(c, LO(ax), LO(ay)), LO(w)); bl = lerp7(bl, blend4(c + 8, LO(bx), LO(by)), LO(w)); } if (halves & 2) { ah = lerp7(ah, blend4(c + 4, HI(ax), HI(ay)), HI(w)); bh = lerp7(bh, blend4(c + 12, HI(bx), HI(by)), HI(w)); }
            wa = Q6_W_vcombine_VV(ah, al); wb = Q6_W_vcombine_VV(bh, bl); }
#elif MIX == 4
        if ((flags & 1) && far[i]) {  // beside a border where vectors lie apart: the pictures of the four cells are mixed, not their vectors
            V mx[2], mn[2]; for (int k = 0; k < 2; k++) { const V a = r0->L[k][i], b = r0->R[k][i], c = r1->L[k][i], d = r1->R[k][i]; mx[k] = Q6_Vh_vmax_VhVh(Q6_Vh_vmax_VhVh(a, b), Q6_Vh_vmax_VhVh(c, d)); mn[k] = Q6_Vh_vmin_VhVh(Q6_Vh_vmin_VhVh(a, b), Q6_Vh_vmin_VhVh(c, d)); }
            Q q = Q6_Q_vcmp_gt_VhVh(Q6_Vh_vadd_VhVh_sat(Q6_Vh_vsub_VhVh_sat(mx[0], mn[0]), Q6_Vh_vsub_VhVh_sat(mx[1], mn[1])), VH(6 * LESS * 64)); q = Q6_Q_vcmp_gtand_QVhVh(q, HW(F_W), VH(6));
            const V m = Q6_V_vand_QR(q, -1); V *c = s + 16 * B64; V any = Q6_V_vor_VV(m, Q6_V_vror_VR(m, 32)); any = Q6_V_vor_VV(any, Q6_V_vror_VR(any, 16)); any = Q6_V_vor_VV(any, Q6_V_vror_VR(any, 8)); any = Q6_V_vor_VV(any, Q6_V_vror_VR(any, 4));
            // (folding by 32, 16, 8 and 4 bytes: word 0 now speaks for bytes 0..63, word 16 for 64..127)
            const int halves = (Q6_R_vextract_VR(any, 0) ? 1 : 0) | (Q6_R_vextract_VR(any, 64) ? 2 : 0); if (halves) { const V px = Q6_Vh_vadd_VhVh(tabs[2 * B64 + 2], VH(i * 64)), z = Q6_V_vzero(), m63 = VH(63); V gx[4], gy[4]; g_border++;
                for (int k = 0; k < 4; k++) { const Row *w = k & 2 ? r1 : r0; const V vx = k & 1 ? w->R[F_VX][i] : w->L[F_VX][i], vy = k & 1 ? w->R[F_VY][i] : w->L[F_VY][i], nx = Q6_Vh_vsub_VhVh(z, vx), ny = Q6_Vh_vsub_VhVh(z, vy); gx[k] = vx; gy[k] = vy;
                    if (in[i]) { inner(ringA, nx, ny, px, y, c + 16 * k, halves); inner(ringB, vx, vy, px, y, c + 16 * k + 8, halves); } else { fetch(ringA, nx, ny, px, y, c + 16 * k); fetch(ringB, vx, vy, px, y, c + 16 * k + 8); } }
                const VV X = four(Q6_Vh_vasr_VhR(tabs[B64 + i], 8)), M = four(m); VV FX[2][4], FY[2][4]; for (int k = 0; k < 4; k++) { FX[0][k] = four(Q6_V_vand_VV(Q6_Vh_vsub_VhVh(z, gx[k]), m63)); FY[0][k] = four(Q6_V_vand_VV(Q6_Vh_vsub_VhVh(z, gy[k]), m63)); FX[1][k] = four(Q6_V_vand_VV(gx[k], m63)); FY[1][k] = four(Q6_V_vand_VV(gy[k], m63)); }
#define CORNERS(H, bit, off) if (halves & bit) { const Q ql = Q6_Q_vand_VR(H(M), -1); const V x = H(X); for (int p = 0; p < 2; p++) { const V *t = c + 8 * p + off; const V u = lerp7(blend4(t, H(FX[p][0]), H(FY[p][0])), blend4(t + 16, H(FX[p][1]), H(FY[p][1])), x), v = lerp7(blend4(t + 32, H(FX[p][2]), H(FY[p][2])), blend4(t + 48, H(FX[p][3]), H(FY[p][3])), x), l = lerp7(u, v, wy7); \
                    if (p) { if (bit == 1) wb = Q6_W_vcombine_VV(HI(wb), sel(ql, l, LO(wb))); else wb = Q6_W_vcombine_VV(sel(ql, l, HI(wb)), LO(wb)); } else { if (bit == 1) wa = Q6_W_vcombine_VV(HI(wa), sel(ql, l, LO(wa))); else wa = Q6_W_vcombine_VV(sel(ql, l, HI(wa)), LO(wa)); } } }
                CORNERS(LO, 1, 0) CORNERS(HI, 2, 4) } }
#endif
        V hz = HW(F_Z), hx = Q6_V_vzero(); const int mix = g_mm[r0 - rows].hi[F_X][i] | g_mm[r1 - rows].hi[F_X][i], still = g_mm[r0 - rows].hi[F_Y][i] | g_mm[r1 - rows].hi[F_Y][i]; if (mix) hx = HW(F_X);  // what is nought in every cell around changes nothing
        if (!in[i]) { const V xo = Q6_V_vxor_VV(oa, ob); const Q qx = Q6_Q_vand_VR(xo, -1), qb = Q6_Q_vand_VR(Q6_V_vand_VV(ob, xo), -1); hz = sel(qx, sel(qb, VH(128), Q6_V_vzero()), hz); hx = sel(qx, Q6_V_vzero(), hx); }
        const VV Z = four(hz), K = four(hx);
        V c[2], mean[2], chg[2];
        for (int h = 0; h < 2; h++) { const V a = pa[2 * i + h], b = pb[2 * i + h], va = h ? HI(wa) : LO(wa), vb = h ? HI(wb) : LO(wb), zz = h ? HI(Z) : LO(Z), kk = h ? HI(K) : LO(K); mean[h] = Q6_Vub_vavg_VubVub_rnd(a, b); c[h] = lerp7(vb, va, zz);
            if (flags & 2) { if (mix || still) { const V ch = most(Q6_Vub_vabsdiff_VubVub(a, b), rep); chg[h] = ch; if (mix) { const V md = Q6_Vub_vmax_VubVub(Q6_Vub_vmin_VubVub(va, vb), Q6_Vub_vmin_VubVub(Q6_Vub_vmax_VubVub(va, vb), mean[h]));
                const VV p = Q6_Wuh_vmpy_VubVub(kk, Q6_Vb_vlut32_VbVbR(Q6_Vub_vmin_VubVub(Q6_Vub_vsub_VubVub_sat(ch, VB(12)), VB(31)), T1, 0)); c[h] = lerp7(c[h], md, Q6_Vub_vasr_VhVhR_rnd_sat(HI(p), LO(p), 7)); } } } }
        if (flags & 2) {  // pixels that changed less than the warp would change them
            const V hy = still ? HW(F_Y) : Q6_V_vzero(); V *t = s + 16 * B64; if (still) { const V e = Q6_Vh_vpacke_VwVw(chg[1], chg[0]), m = Q6_Vh_vpacke_VwVw(most(Q6_Vub_vabsdiff_VubVub(mean[1], c[1]), rep), most(Q6_Vub_vabsdiff_VubVub(mean[0], c[0]), rep)), ff = VH(255);
            const V p = Q6_Vh_vasl_VhR(Q6_V_vand_VV(e, ff), 7), q = Q6_Vh_vadd_VhVh_sat(Q6_Vh_vasl_VhR(Q6_V_vand_VV(m, ff), 7), VH(131));
            Q6_vgather_ARMVh(t, (int)rec, 65535, RE(q)); V d = Q6_Vh_vmax_VhVh(Q6_Vh_vsub_VhVh(p, q), Q6_V_vzero()); d = Q6_Vh_vmin_VhVh(Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vmin_VhVh(d, q), t[0]), VH(128));  // 0..128
            const V s7 = Q6_Vh_vasl_VhR(d, 7), s2 = Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vasl_VhR(Q6_Vh_vmin_VhVh(d, VH(127)), 8), s7), sm = Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vasl_VhR(s2, 1), Q6_Vh_vsub_VhVh(VH(384), Q6_Vh_vasl_VhR(d, 1)));  // s*s*(3-2s) * 128
            V k = Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vasl_VhR(hy, 7), Q6_Vh_vasl_VhR(Q6_Vh_vmax_VhVh(Q6_Vh_vsub_VhVh(VH(128), sm), Q6_V_vzero()), 1)); k = Q6_Vh_vmin_VhVh(k, VH(128)); const VV KK = four(k); c[0] = lerp7(c[0], mean[0], LO(KK)); c[1] = lerp7(c[1], mean[1], HI(KK)); }
            // both warps can agree on a wrong place: no darker or brighter than what both pictures show near by
            const V l = luma(c[0], c[1]), z = Q6_Vh_vmin_VhVh(Q6_Vh_vmax_VhVh(l, HW(F_LO)), HW(F_HI)), room = Q6_Vh_vsub_VhVh(luma(mean[0], mean[1]), l), dz = Q6_Vh_vsub_VhVh(z, l), ar = Q6_Vh_vabs_Vh(room);
            Q6_vgather_ARMVh(t + 1, (int)rec, 65535, RE(ar)); Q ok = Q6_Q_vcmp_gt_VhVh(ar, VH(130)); ok = Q6_Q_vcmp_gtand_QVhVh(ok, Q6_V_vxor_VV(Q6_V_vxor_VV(dz, room), VH(-1)), VH(-32768)); ok = Q6_Q_vcmp_gtand_QVhVh(ok, VH(64), hy);
            const Q same = Q6_Q_vcmp_gt_VhVh(Q6_V_vzero(), Q6_V_vxor_VV(dz, room)); V kz = Q6_Vh_vmin_VhVh(Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vmin_VhVh(Q6_Vh_vabs_Vh(dz), ar), t[1]), VH(128)); kz = sel(same, Q6_V_vzero(), sel(ok, kz, Q6_V_vzero())); const VV N = four(kz); c[0] = lerp7(c[0], mean[0], LO(N)); c[1] = lerp7(c[1], mean[1], HI(N)); }
        out[2 * i] = Q6_V_vor_VV(c[0], Q6_V_vsplat_R(0xff000000)); out[2 * i + 1] = Q6_V_vor_VV(c[1], Q6_V_vsplat_R(0xff000000)); } }

static void load(int y) { V *da = (V *)(ringA + AT_LINE(y) * 8192), *db = (V *)(ringB + AT_LINE(y) * 8192); const V *sa = (const V *)(J.a + y * W * 4), *sb = (const V *)(J.b + y * W * 4); for (int i = 0; i < WV; i++) { da[i] = sa[i]; db[i] = sb[i]; } da[WV] = Q6_V_vsplat_R(((const int *)sa)[W - 1]); db[WV] = Q6_V_vsplat_R(((const int *)sb)[W - 1]); }
static const uint8_t *g_small; static volatile Ctl *g_ctl; static void line(volatile void *p);  // the call in hand, when its newer picture may still be half drawn: top, whole = its number once the small one or the upper half, all of it is there
static void rest(int all) { const uint64_t t0 = utimer(); while ((all ? g_ctl->whole : g_ctl->top) != g_ctl->req && utimer() - t0 < 1000000) { __asm__ volatile("pause(#200)"); line(g_ctl); } }
#include "motion.h"
static volatile int g_mode, g_both;
static volatile int c_prep[GH + 1], c_draw[GH + 1];
static int16_t g_rec[32768] __attribute__((aligned(128))); static volatile int g_wide;
static int want(int q) { const int y = (q < GH ? q * CELL + CELL / 2 : H) + MAXV + 3; return q < 0 ? 0 : y > H ? H : y; }
static void prep(int q, V *s) { const int have = want(q - 1), need = want(q), nl = (need - have + 1) / 2, ne = q ? NF : 2 * NF;
    for (int k; (k = __sync_fetch_and_add(&c_prep[q], 1)) < nl + ne;) if (k < nl) { const int y = have + 2 * k, e = y + 2 < need ? y + 2 : need; if (e + 12 <= H) { l2(J.a + (y + 12) * W * 4, W * 4, 2, W * 4); l2(J.b + (y + 12) * W * 4, W * 4, 2, W * 4); } for (int i = y; i < e; i++) load(i); }
        else { const int i = k - nl; if (q) expand(q, &rows[(q + 1) % 3], s, i); else expand(i / NF - 1, &rows[i / NF], s, i % NF); } }
static void work(int id) {
    V *s = scratch + id * (B64 * 16 + 96); const int lock = qurt_hvx_lock ? qurt_hvx_lock(1) : -1; if (g_mode) motion(id, s, g_both); if (g_small) { if (id == 0) rest(1); barrier(); } if (id == 0) J.cell = 0; barrier();
    if (g_mode && g_cut) { for (int k; (k = __sync_fetch_and_add(&J.cell, 1)) < H / 8;) { const V *f = (const V *)(J.a + k * 8 * W * 4); V *t = (V *)(J.o + k * 8 * W * 4); l2(J.a + (k + 1 < H / 8 ? k + 1 : k) * 8 * W * 4, W * 4, 8, W * 4); for (int i = 0; i < 8 * W * 4 / 128; i++) t[i] = f[i]; }  // the scene changed: nothing between the two, the older picture stays (mid.comp, how.w = 1)
        if (!lock) qurt_hvx_unlock(); barrier(); return; }
    for (int n; (n = __sync_fetch_and_add(&J.cell, 8)) < GH * NF + 128;) if (n >= GH * NF) { const int k = (n - GH * NF) * 4; l2(g_rec + k * 64, 4096, 1, 4096); for (int i = k; i < k + 32; i++) ((V *)rec)[i] = ((const V *)g_rec)[i]; } else for (int i = n; i < n + 8; i++) { const int16_t *f = J.f + i * GW; int16_t *d = cells + i * 192; const V e = Q6_Vh_vsplat_R(f[GW - 1]), a = *(HVX_UVector *)f, b = *(HVX_UVector *)(f + 64), c = *(HVX_UVector *)(f + 96);
        *(V *)(d + 128) = e; *(HVX_UVector *)(d + 1) = a; *(HVX_UVector *)(d + 65) = b; *(HVX_UVector *)(d + 97) = c; d[0] = f[0]; __asm__ volatile("" ::: "memory"); }
    barrier();
    if (id == 0) { int m = 0; const int16_t *f = J.f; for (int y = 0; y < GH; y++) { const int16_t *v = f + (y * NF + F_VY) * GW; for (int x = 0; x < GW; x++) { const int a = v[x] < 0 ? -v[x] : v[x]; if (a > m) m = a; } } g_wide = m > (RING - MAXV - 28) * 64; } barrier();
    // The rows between the middles of two rows of cells. What the next ones need is made ready while these are drawn, one meeting of the
    // threads each; with vectors so long that the next lines would fall on ones still wanted, in two goes.
    uint64_t t0 = utimer(); prep(0, s); barrier(); if (id == 0) g_load += utimer() - t0;
    for (int q = 0; q <= GH; q++) { const int y0 = q ? q * CELL - CELL / 2 : 0, y1 = q < GH ? q * CELL + CELL / 2 : H; const Row *r0 = &rows[q % 3], *r1 = &rows[(q + 1) % 3]; if (id == 0) t0 = utimer();
        for (int y; (y = y0 + __sync_fetch_and_add(&c_draw[q], 1)) < y1;) draw(y, r0, r1, s);
        if (q < GH) { if (g_wide) barrier(); prep(q + 1, s); } barrier(); if (id == 0) g_draw += utimer() - t0; }
    if (!lock) qurt_hvx_unlock(); }
// The result turned for a panel that stands upright. Way 1: pixel (x, y) goes to (H-1-y, x), way 2: to (y, W-1-x). Blocks of 32 x 32, rows of OSTR bytes.
#define OSTR (((H + 63) & ~63) * 4)
static uint8_t *g_rm; static int g_way; extern HID uint8_t fg_upright[];  // one.c: one for all three
static void turn(int x, const uint8_t *src, uint8_t *dst) { V a[32], b[32]; const int w = g_way == 2; uint8_t *rows = dst + (w ? WV - 1 - x : x) * 32 * OSTR;
    for (int y0 = w ? 0 : -(-H & 31); y0 < H; y0 += 32) { if (y0 + 64 <= H) l2(src + (y0 + 32) * W * 4 + x * 128, 128, 32, W * 4);
        for (int k = 0; k < 32; k++) { int y = w ? y0 + k : y0 + 31 - k; if (y < 0) y = 0; if (y >= H) y = H - 1; a[k] = *(const V *)(src + y * W * 4 + x * 128); }
        V *p = a, *q = b; for (int r = 0; r < 5; r++) { for (int i = 0; i < 16; i++) { const VV v = Q6_W_vshuff_VVR(p[i + 16], p[i], -4); q[2 * i] = Q6_V_lo_W(v); q[2 * i + 1] = Q6_V_hi_W(v); } V *t = p; p = q; q = t; }
        uint8_t *d = rows + (w ? y0 : H - 32 - y0) * 4; for (int i = 0; i < 32; i++) *(V *)(d + (w ? 31 - i : i) * OSTR) = p[i]; }
    for (int i = 0; i < 32 * OSTR; i += 64) __asm__ volatile("dccleaninva(%0)" : : "r"(rows + i) : "memory"); __asm__ volatile("syncht" : : : "memory"); }
// Pictures mapped once (fastrpc_mmap on the CPU side) and named by their fd: no cache upkeep of 24 MB in every call. What is left is ours:
// the newer picture out of our caches before it is read (the older one was the newer one a call ago), the result written back at the end.
extern int HAP_mmap_get(int, void **, uint64_t *) WEAK; static int g_own; static uint64_t g_cache;
static struct { int fd; void *p; } g_map[40]; static int g_maps;
static void *mapped(int fd) { for (int i = 0; i < g_maps; i++) if (g_map[i].fd == fd) return g_map[i].p; void *v = 0; uint64_t pa; if (!HAP_mmap_get || g_maps == 40 || HAP_mmap_get(fd, &v, &pa) || !v) return 0; g_map[g_maps].fd = fd; g_map[g_maps++].p = v; return v; }
static void clean(const uint8_t *p, int inv) { const uint64_t t0 = utimer(); (void)t0; for (int k; (k = __sync_fetch_and_add(&J.cell, 1)) < H / 8;) { const uint8_t *q = p + k * 8 * W * 4; if (inv) for (int i = 0; i < 8 * W * 4; i += 64) __asm__ volatile("dccleaninva(%0)" : : "r"(q + i) : "memory"); else for (int i = 0; i < 8 * W * 4; i += 64) __asm__ volatile("dccleana(%0)" : : "r"(q + i) : "memory"); } __asm__ volatile("syncht" : : : "memory"); }
static void entry(void *p) { const int id = (int)p; if (g_own) { const uint64_t t0 = utimer(); clean(J.b, 1); barrier(); if (g_both) { if (id == 0) J.cell = 0; barrier(); clean(J.a, 1); barrier(); } if (id == 0) { J.cell = 0; g_cache = utimer() - t0; } barrier(); }
    work(id); if (g_own) { barrier(); const uint64_t t0 = utimer(); if (id == 0) J.cell = 0; barrier(); if (g_rm) { const int lock = qurt_hvx_lock ? qurt_hvx_lock(1) : -1; for (int n; (n = __sync_fetch_and_add(&J.cell, 1)) < WV;) turn(n, J.o, g_rm); if (!lock) qurt_hvx_unlock(); } else clean(J.o, 1); barrier(); if (id == 0) g_cache += utimer() - t0; } }

static int g_type;
static int vote(int type, int corner) {
    if (!HAP_power_set) return -99; struct { int type, pad; unsigned char set_en, en; int opt; unsigned char set_lat; unsigned lat; unsigned char set_core; int core[6]; unsigned char set_bus; int bus[6]; unsigned char set_sleep, sleep; int more[16]; } r; memset(&r, 0, sizeof r);
    static int me; r.type = type; r.set_en = 1; r.en = !corner; r.opt = corner ? 0x10 : 1; r.set_lat = 1; r.lat = corner ? 40 : 1000; r.set_core = r.set_bus = 1; for (int i = 0; i < 3; i++) r.core[i] = r.bus[i] = corner; return HAP_power_set(&me, &r); }
static int run(const Args *a, arg_t *p, Stats *st) {
    if (a->threads < 1) return 0x41; const unsigned sz = VTCM;
    if (!g_v) { cres at; memset(&at, 0, sizeof at); PK(attr_init)(&at); if (PK(attr_set_serialize)) PK(attr_set_serialize)(&at, 0); PK(attr_set_vtcm_param)(&at, sz, 1); g_ctx = PK(acquire)(&at, 100000); if (g_ctx) g_v = PK(attr_get_vtcm_ptr)(&at); if (!g_v) return 0x42; }
    uint8_t *v = g_v;
#if PANEL == 960
    rec = (int16_t *)v; v += 65536; ringA = v; ringB = v + RINGB; v += AREA; cells = (int16_t *)v; v += GH * NF * 384; rows = (Row *)v; v += 3 * sizeof(Row);
#elif defined SMALL
    static int16_t far_cells[GH * NF * 192] __attribute__((aligned(128))); static Row far_rows[3] __attribute__((aligned(128)));
    rec = (int16_t *)v; v += 65536; ringA = v; ringB = v += RINGB; v += RINGB; cells = far_cells; rows = far_rows;
#else
    ringA = v; ringB = v += RINGB; v += RINGB; cells = (int16_t *)v; v += GH * NF * 384; rows = (Row *)v; v += 3 * sizeof(Row); v = (uint8_t *)(((int)v + 65535) & ~65535); rec = (int16_t *)v; v += 65536;
#endif
    tabs = (V *)v; v += 128 * (2 * B64 + 4); scratch = (V *)v; v += 128 * NT * (B64 * 16 + 96); st->vtcm = v - g_v; if (v - g_v > sz) return 0x43;
    J.a = p[1].buf.pv; J.b = p[2].buf.pv; J.f = g_mode ? g_f : p[3].buf.pv; J.o = p[4].buf.pv; J.flags = a->flags; if (((int)J.a | (int)J.b | (int)J.o) & 127) return 0x44;
    const int units = qurt_hvx_get_units ? qurt_hvx_get_units() : 0; st->units = units; J.t = a->threads > NT ? NT : a->threads; if (units >> 8 && J.t > units >> 8) J.t = units >> 8; st->threads = J.t; g_type = a->vote >> 8; static uint32_t asked; static int asked_rc; if (a->vote && a->vote != asked) { asked = a->vote; asked_rc = vote(a->vote >> 8, a->vote & 255); } st->vote = a->vote ? asked_rc : 1;  // it stays until taken back
    enum { KEEP = 128 * (2 * B64 + 4) / 8 }; static uint64_t keep[KEEP]; static int tables; uint64_t *kp = (uint64_t *)tabs; if (tables) for (int i = 0; i < KEEP; i++) kp[i] = keep[i]; else { tables = 1; int16_t *t = (int16_t *)tabs; for (int x = 0; x < W; x++) { const int c = (x + CELL / 2) / CELL, f = (x + CELL / 2) % CELL; t[x] = 2 * c; t[B64 * 64 + x] = (f * 2 + 1) * 32767 / (2 * CELL); }
    int8_t *l = (int8_t *)&tabs[2 * B64]; for (int i = 0; i < 128; i++) l[i] = 0; for (int i = 0; i < 32; i++) { int n = (i + 12) * 100 - 1275; int d = n <= 0 ? 0 : n >= 1785 ? 1024 : n * 1024 / 1785; int s = d * d / 1024 * (3072 - 2 * d) / 1024; l[2 * i] = (int8_t)(127 - s * 127 / 1024); } uint8_t *u = (uint8_t *)&tabs[2 * B64 + 1]; for (int i = 0; i < 128; i++) u[i] = i & 3; int16_t *h = (int16_t *)&tabs[2 * B64 + 2]; for (int i = 0; i < 64; i++) h[i] = i; for (int i = 0; i < 32; i++) ((int *)&tabs[2 * B64 + 3])[i] = i;
    for (int i = 0; i < 1024; i++) { const int r = i < 5 ? 32767 : 262144 / (2 * i + 1); for (int k = 0; k < 32; k++) g_rec[i * 32 + k] = r > 32767 ? 32767 : r; }
    for (int i = 0; i < 3; i++) { memset(g_rep[i], 0, 128); for (int b = 0; b < 128; b++) { const int from = 2 * ((i * 64 + b / 2 + CELL / 2) / CELL - (i * 64 + CELL / 2) / CELL) + (b & 1); for (int at = b, o = 1; o < 128; o <<= 1) if ((at ^ from) & o) { g_rep[i][at] |= o; at ^= o; } } } for (int i = 0; i < KEEP; i++) keep[i] = kp[i]; }  // made once and copied in every call: the VTCM does not keep what is in it from one call to the next
    const uint64_t c0 = pcycle(), t0 = utimer();
    J.cell = 0; if (g_mode) { layout(); if (g_used > AREA) return 0x46; g_cur ^= 1; memset(g_tm, 0, sizeof g_tm); }
    st->prep = utimer() - t0; g_load = g_draw = g_exp = 0; g_border = 0; for (int i = 0; i <= GH; i++) c_prep[i] = c_draw[i] = 0; b_count = 0; b_gen = 0; __sync_synchronize();
    unsigned short prio = 100; const int pr = qurt_thread_get_priority(qurt_thread_get_id()); if (pr > 0 && pr < 255) prio = pr; unsigned tid[NT]; 
    for (int i = 0; i < J.t; i++) { qattr_t at; memset(&at, 0, sizeof at); at.name[0] = 'd'; at.name[1] = '0' + i; at.prio = prio; at.tt = (unsigned short)-2; at.aff = at.bus = 0xff; at.stack = STACK; at.sp = stacks[i]; const int rc = qurt_thread_create(&tid[i], &at, entry, (void *)i); if (rc) { st->rc = rc; return 0x45; } }
    for (int i = 0; i < J.t; i++) { int s; qurt_thread_join(tid[i], &s); }
    st->cyc = pcycle() - c0; st->ticks = utimer() - t0; st->load = g_load; st->draw = g_draw; st->exp = g_exp; st->border = g_border; return 0; }
static void remember(const float *q) { for (int i = 0; i < CW * CH; i++) for (int k = 0; k < 4; k++) g_hist[(i / CW * 4 + k) * CW + i % CW] = q[i * 4 + k]; q += CW * CH * 4; for (int i = 0; i < GW * GH; i++) for (int k = 0; k < 2; k++) g_vp[(i / GW * 2 + k) * GW + i % GW] = q[i * 4 + k]; }
extern void qurt_timer_sleep(unsigned long long) WEAK;
static void line(volatile void *p) { __asm__ volatile("dccleaninva(%0)\n syncht" : : "r"(p) : "memory"); __asm__ volatile("dccleaninva(%0)\n syncht" : : "r"((char *)p + 64) : "memory"); }
// Some devices (Snapdragon 8 Elite Gen 5) end the whole program when one call takes longer than 10 s. So it goes back to the CPU after 3, when nothing is to be done,
// which is right after a picture as a rule, and is called again at once.
enum { STAY = 3 * 19200000 };
HID int ENTRY(uint64_t h, uint32_t sc, arg_t *p) {
    switch ((sc >> 24) & 31) { case 0: p[2].h64 = 0x46470002u; return 0; case 1: if (g_ctx) PK(release)(g_ctx); g_ctx = 0; g_v = 0; if (g_type) vote(g_type, 0); return 0;
    }
    if (((sc >> 24) & 31) == 6) { struct { Args a; int fd[3]; } q; if (p[0].buf.n < sizeof q) return 0x27; memcpy(&q, p[0].buf.pv, sizeof q); Stats st; memset(&st, 0, sizeof st); arg_t v[7]; memset(v, 0, sizeof v); void *a = mapped(q.fd[0]), *b = mapped(q.fd[1]), *o = mapped(q.fd[2]); if (!HAP_mmap_get) return 0x50; if (!a || !b || !o) return 0x51;
        if (q.a.load) { if (p[1].buf.n < (CW * CH + GW * GH) * 16) return 0x28; remember(p[1].buf.pv); } v[1].buf.pv = a; v[2].buf.pv = b; v[4].buf.pv = o; g_mode = 1; g_both = q.a.load; g_own = 1; const int r = run(&q.a, v, &st); g_own = 0; g_tm[7] = g_cache; memcpy(st.tm, g_tm, sizeof st.tm); st.cut = g_cut; memcpy(p[2].buf.pv, &st, sizeof st); return r; }
    if (((sc >> 24) & 31) == 7) { struct { Args a; int fd; } q; if (p[0].buf.n < sizeof q) return 0x27; memcpy(&q, p[0].buf.pv, sizeof q); Ctl *c = mapped(q.fd); if (!c) return 0x51; if (!qurt_timer_sleep) return 0x52; line(&c->done); uint32_t seen = c->done, naps = 0; const uint64_t came = utimer(); Stats st; q.a.load = 0;
        for (;;) { line(c); if (c->stop) return 0; if (c->req == seen) { if (utimer() - came > STAY) return 0; qurt_timer_sleep(50); naps++; continue; } seen = c->req; if (c->fault == 1) for (int i = 0; i < 20000; i++) qurt_timer_sleep(1000); arg_t v[7]; memset(v, 0, sizeof v); int r = 0x51; if ((v[1].buf.pv = mapped(c->fd[0])) && (v[2].buf.pv = mapped(c->fd[1])) && (v[4].buf.pv = mapped(c->fd[2]))) { g_mode = 1; g_both = c->both != 0; g_own = 1; g_ctl = c; g_small = c->look ? mapped(c->look) : 0; g_way = c->way; if (g_way) { g_rm = v[4].buf.pv; v[4].buf.pv = fg_upright; } r = run(&q.a, v, &st); g_rm = 0; g_ctl = 0; g_small = 0; g_own = 0; }
            c->rc = r; c->sleeps = naps; __asm__ volatile("syncht" : : : "memory"); c->done = seen; line(&c->done); } }
    return 0x2f; }
