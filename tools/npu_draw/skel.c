// The drawing step (motion/shaders/mid.comp) for the compute DSP: both pictures moved along a smooth field and mixed, with its rules
// against broken places. Our own code. How a skel loads into an unsigned PD and the OS names: learned from lightforge-hvx (MIT).
#include <stddef.h>
#include <stdint.h>
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#include "p.h"
#define EXPORT __attribute__((visibility("default")))
#define WEAK __attribute__((weak))
#define HID __attribute__((visibility("hidden")))
#define INL static inline __attribute__((always_inline))
typedef HVX_Vector V; typedef HVX_VectorPair VV; typedef HVX_VectorPred Q; typedef union { struct { void *pv; uint32_t n; } buf; uint64_t h64; } arg_t;
extern int qurt_hvx_lock(int) WEAK; extern int qurt_hvx_unlock(void) WEAK; extern int qurt_hvx_get_units(void) WEAK;
typedef struct { char name[16]; unsigned char part, aff; unsigned short prio; unsigned char asid, bus; unsigned short tt; unsigned stack; void *sp; unsigned char pad[96]; } qattr_t;
extern int qurt_thread_create(unsigned *, qattr_t *, void (*)(void *), void *) WEAK; extern int qurt_thread_join(unsigned, int *) WEAK; extern unsigned qurt_thread_get_id(void) WEAK; extern int qurt_thread_get_priority(unsigned) WEAK;
extern int HAP_power_set(void *, void *) WEAK;
HID void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
HID void *memset(void *d, int c, size_t n) { unsigned char *a = d; while (n--) *a++ = (unsigned char)c; return d; }
HID unsigned __hexagon_udivsi3(unsigned n, unsigned d) { unsigned q = 0, r = 0; for (int i = 31; i >= 0; i--) { r = (r << 1) | ((n >> i) & 1); if (r >= d) { r -= d; q |= 1u << i; } } return q; }
HID int __hexagon_divsi3(int n, int d) { unsigned q = __hexagon_udivsi3(n < 0 ? -n : n, d < 0 ? -d : d); return (n < 0) != (d < 0) ? -(int)q : (int)q; }
INL uint64_t pcycle(void) { uint64_t v; __asm__ volatile("%0 = upcycle" : "=r"(v)); return v; }
INL uint64_t utimer(void) { uint64_t v; __asm__ volatile("%0 = utimer" : "=r"(v)); return v; }
typedef struct { uint64_t o[32]; } cres;
#define CR(r, n, a) extern r HAP_compute_res_##n a WEAK; extern r compute_resource_##n a WEAK;
CR(int, attr_init, (cres *)) CR(int, attr_set_serialize, (cres *, unsigned char)) CR(int, attr_set_vtcm_param, (cres *, unsigned, unsigned char)) CR(unsigned, acquire, (cres *, unsigned)) CR(void *, attr_get_vtcm_ptr, (cres *)) CR(int, release, (unsigned))
#define PK(n) (HAP_compute_res_##n ? HAP_compute_res_##n : compute_resource_##n)
static unsigned g_ctx; static uint8_t *g_v;

enum { W = 1920, H = 1080, GW = 160, GH = 90, CELL = 12, B64 = W / 64, RING = 256, MAXV = 116, NT = 6, STACK = 64 * 1024 };
enum { F_VX, F_VY, F_LO, F_HI, F_X, F_Y, F_Z, F_W, NF };  // vectors in 1/64 pixel; lowest and highest brightness * 128; the four of mix.comp, 0..128
#define RINGB (RING * 8192u)
typedef struct { V L[NF][B64], R[NF][B64], M[NF][B64]; } Row;  // a row of cells for every pixel: the cell to the left, to the right, and between
static struct { const uint8_t *a, *b; const int16_t *f; uint8_t *o; int t, flags; volatile int next, cell; } J;
static uint8_t *ringA, *ringB; static int16_t *cells, *rec; static Row *rows; static V *scratch; static V *tabs; // VTCM
static uint8_t stacks[NT][STACK] __attribute__((aligned(128)));
static volatile int b_count, b_gen; static uint64_t g_load, g_draw, g_exp; static uint32_t g_border;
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

static void expand(int r, Row *o, V *tmp, int k) {  // r -1..GH, clamped
    const int c = r < 0 ? 0 : r >= GH ? GH - 1 : r; const int16_t *src = cells + c * NF * 192; const int mu = 192 * NF * 2 - 1;
    { for (int i = 0; i < B64; i++) { Q6_vgather_ARMVh(&tmp[2 * i], (int)(src + k * 192), mu, tabs[i]); Q6_vgather_ARMVh(&tmp[2 * i + 1], (int)(src + k * 192), mu, Q6_Vh_vadd_VhVh(tabs[i], VH(2))); }
        for (int i = 0; i < B64; i++) { o->L[k][i] = tmp[2 * i]; o->R[k][i] = tmp[2 * i + 1]; o->M[k][i] = lerph(tmp[2 * i], tmp[2 * i + 1], tabs[B64 + i]); } } }

typedef struct { V fx, fy, out; } Pos;
INL Pos fetch(const uint8_t *ring, V vx, V vy, V px, int y, V *t) {  // 64 pixels, the four around each: t[0..7]
    const V z = Q6_V_vzero(), mw = VH(W - 1), mh = VH(H - 1); Pos p; const V dx = Q6_Vh_vadd_VhVh(px, Q6_Vh_vasr_VhR(vx, 6)), dy = Q6_Vh_vadd_VhVh(VH(y), Q6_Vh_vasr_VhR(vy, 6)), one = VH(1), m63 = VH(63);
    p.fx = Q6_V_vand_VV(vx, m63); p.fy = Q6_V_vand_VV(vy, m63);
    const V ox = Q6_Vh_vadd_VhVh(px, Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(vx, VH(32)), 6)), oy = Q6_Vh_vadd_VhVh(VH(y), Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(vy, VH(32)), 6));
    Q q = Q6_Q_vcmp_gt_VhVh(z, ox); q = Q6_Q_vcmp_gtor_QVhVh(q, ox, mw); q = Q6_Q_vcmp_gtor_QVhVh(q, z, oy); q = Q6_Q_vcmp_gtor_QVhVh(q, oy, mh); p.out = Q6_V_vand_QR(q, -1);
#define CL(v, m) Q6_Vh_vmin_VhVh(Q6_Vh_vmax_VhVh(v, z), m)
    const V x0 = CL(dx, mw), x1 = CL(Q6_Vh_vadd_VhVh(dx, one), mw), r = VH(RING - 1), y0 = Q6_V_vand_VV(CL(dy, mh), r), y1 = Q6_V_vand_VV(CL(Q6_Vh_vadd_VhVh(dy, one), mh), r);
    const VV X0 = Q6_Wuw_vunpack_Vuh(Q6_Vh_vasl_VhR(x0, 2)), X1 = Q6_Wuw_vunpack_Vuh(Q6_Vh_vasl_VhR(x1, 2)), Y0 = Q6_Wuw_vunpack_Vuh(y0), Y1 = Q6_Wuw_vunpack_Vuh(y1); const int mu = RINGB - 1, rt = (int)ring;
#define G(i, half) { const V a0 = Q6_V_##half##_W(X0), a1 = Q6_V_##half##_W(X1), b0 = Q6_Vw_vasl_VwR(Q6_V_##half##_W(Y0), 13), b1 = Q6_Vw_vasl_VwR(Q6_V_##half##_W(Y1), 13); \
    Q6_vgather_ARMVw(&t[i], rt, mu, Q6_V_vor_VV(a0, b0)); Q6_vgather_ARMVw(&t[i + 1], rt, mu, Q6_V_vor_VV(a1, b0)); Q6_vgather_ARMVw(&t[i + 2], rt, mu, Q6_V_vor_VV(a0, b1)); Q6_vgather_ARMVw(&t[i + 3], rt, mu, Q6_V_vor_VV(a1, b1)); }
    G(0, lo) G(4, hi) return p; }
INL VV blend(const V *t, V fx, V fy) { const VV X = four(fx), Y = four(fy); const V xl = Q6_V_lo_W(X), xh = Q6_V_hi_W(X);
    return Q6_W_vcombine_VV(lerp6(lerp6(t[4], t[5], xh), lerp6(t[6], t[7], xh), Q6_V_hi_W(Y)), lerp6(lerp6(t[0], t[1], xl), lerp6(t[2], t[3], xl), Q6_V_lo_W(Y))); }
#define LO Q6_V_lo_W
#define HI Q6_V_hi_W
INL V most(V d, V rep) { const V m = Q6_Vub_vmax_VubVub(Q6_Vub_vmax_VubVub(d, Q6_Vuw_vlsr_VuwR(d, 8)), Q6_Vuw_vlsr_VuwR(d, 16)); return Q6_V_vdelta_VV(m, rep); }
INL V luma(V l, V h) { const int k = (29 << 16) | (150 << 8) | 77; return Q6_Vh_vpacke_VwVw(Q6_Vuw_vlsr_VuwR(Q6_Vuw_vrmpy_VubRub(h, k), 1), Q6_Vuw_vlsr_VuwR(Q6_Vuw_vrmpy_VubRub(l, k), 1)); }

static void draw(int y, const Row *r0, const Row *r1, V *s) {
    const int ph = (y + CELL / 2) % CELL; const V wy = VH((ph * 2 + 1) * 32768 / (2 * CELL)), rep = tabs[2 * B64 + 1], T1 = tabs[2 * B64], wy7 = VB((ph * 2 + 1) * 128 / (2 * CELL));
    const V *pa = (const V *)(ringA + (y & (RING - 1)) * 8192), *pb = (const V *)(ringB + (y & (RING - 1)) * 8192); V *out = (V *)(J.o + y * W * 4);
    Pos A[B64], B[B64]; const int flags = J.flags;
    for (int i = 0; i < B64; i++) { const V px = Q6_Vh_vadd_VhVh(tabs[2 * B64 + 2], VH(i * 64)), vx = lerph(r0->M[F_VX][i], r1->M[F_VX][i], wy), vy = lerph(r0->M[F_VY][i], r1->M[F_VY][i], wy), z = Q6_V_vzero();
        A[i] = fetch(ringA, Q6_Vh_vsub_VhVh(z, vx), Q6_Vh_vsub_VhVh(z, vy), px, y, s + 16 * i); B[i] = fetch(ringB, vx, vy, px, y, s + 16 * i + 8); }
    for (int i = 0; i < B64; i++) {
        VV wa = blend(s + 16 * i, A[i].fx, A[i].fy), wb = blend(s + 16 * i + 8, B[i].fx, B[i].fy);
#define HW(k) lerph(r0->M[k][i], r1->M[k][i], wy)
        if (flags & 1) {  // beside a border where vectors lie apart: the pictures of the four cells are mixed, not their vectors
            V mx[2], mn[2]; for (int k = 0; k < 2; k++) { const V a = r0->L[k][i], b = r0->R[k][i], c = r1->L[k][i], d = r1->R[k][i]; mx[k] = Q6_Vh_vmax_VhVh(Q6_Vh_vmax_VhVh(a, b), Q6_Vh_vmax_VhVh(c, d)); mn[k] = Q6_Vh_vmin_VhVh(Q6_Vh_vmin_VhVh(a, b), Q6_Vh_vmin_VhVh(c, d)); }
            Q q = Q6_Q_vcmp_gt_VhVh(Q6_Vh_vadd_VhVh_sat(Q6_Vh_vsub_VhVh_sat(mx[0], mn[0]), Q6_Vh_vsub_VhVh_sat(mx[1], mn[1])), VH(6 * 3 * 64)); q = Q6_Q_vcmp_gtand_QVhVh(q, HW(F_W), VH(6));
            const V m = Q6_V_vand_QR(q, -1); V *c = s + 16 * B64; V any = Q6_V_vor_VV(m, Q6_V_vror_VR(m, 64)); any = Q6_V_vor_VV(any, Q6_V_vror_VR(any, 32)); any = Q6_V_vor_VV(any, Q6_V_vror_VR(any, 16)); any = Q6_V_vor_VV(any, Q6_V_vror_VR(any, 8)); any = Q6_V_vor_VV(any, Q6_V_vror_VR(any, 4));
            if (Q6_R_vextract_VR(any, 0)) { const V px = Q6_Vh_vadd_VhVh(tabs[2 * B64 + 2], VH(i * 64)), z = Q6_V_vzero(); Pos P[8]; g_border++;
                for (int k = 0; k < 4; k++) { const V *fx = k & 1 ? (k & 2 ? r1 : r0)->R[F_VX] : (k & 2 ? r1 : r0)->L[F_VX], *fy = k & 1 ? (k & 2 ? r1 : r0)->R[F_VY] : (k & 2 ? r1 : r0)->L[F_VY];
                    P[2 * k] = fetch(ringA, Q6_Vh_vsub_VhVh(z, fx[i]), Q6_Vh_vsub_VhVh(z, fy[i]), px, y, c + 16 * k); P[2 * k + 1] = fetch(ringB, fx[i], fy[i], px, y, c + 16 * k + 8); }
                const VV X = four(Q6_Vh_vasr_VhR(tabs[B64 + i], 8)), M = four(m); const Q ql = Q6_Q_vand_VR(LO(M), -1), qh = Q6_Q_vand_VR(HI(M), -1);
                for (int k = 0; k < 2; k++) { VV t[4]; for (int n = 0; n < 4; n++) t[n] = blend(c + 16 * n + 8 * k, P[2 * n + k].fx, P[2 * n + k].fy);
                    const V l = lerp7(lerp7(LO(t[0]), LO(t[1]), LO(X)), lerp7(LO(t[2]), LO(t[3]), LO(X)), wy7), h = lerp7(lerp7(HI(t[0]), HI(t[1]), HI(X)), lerp7(HI(t[2]), HI(t[3]), HI(X)), wy7); VV *w = k ? &wb : &wa; *w = Q6_W_vcombine_VV(sel(qh, h, HI(*w)), sel(ql, l, LO(*w))); } } }
        const V oa = A[i].out, ob = B[i].out, xo = Q6_V_vxor_VV(oa, ob); const Q qx = Q6_Q_vand_VR(xo, -1), qb = Q6_Q_vand_VR(Q6_V_vand_VV(ob, xo), -1);
        const VV Z = four(sel(qx, sel(qb, VH(128), Q6_V_vzero()), HW(F_Z))), K = four(sel(qx, Q6_V_vzero(), HW(F_X)));
        V c[2], mean[2], chg[2];
        for (int h = 0; h < 2; h++) { const V a = pa[2 * i + h], b = pb[2 * i + h], va = h ? HI(wa) : LO(wa), vb = h ? HI(wb) : LO(wb), zz = h ? HI(Z) : LO(Z), kk = h ? HI(K) : LO(K); mean[h] = Q6_Vub_vavg_VubVub_rnd(a, b); c[h] = lerp7(vb, va, zz);
            if (flags & 2) { const V ch = most(Q6_Vub_vabsdiff_VubVub(a, b), rep), md = Q6_Vub_vmax_VubVub(Q6_Vub_vmin_VubVub(va, vb), Q6_Vub_vmin_VubVub(Q6_Vub_vmax_VubVub(va, vb), mean[h])); chg[h] = ch;
                const VV p = Q6_Wuh_vmpy_VubVub(kk, Q6_Vb_vlut32_VbVbR(Q6_Vub_vmin_VubVub(Q6_Vub_vsub_VubVub_sat(ch, VB(12)), VB(31)), T1, 0)); c[h] = lerp7(c[h], md, Q6_Vub_vasr_VhVhR_rnd_sat(HI(p), LO(p), 7)); } }
        if (flags & 2) {  // pixels that changed less than the warp would change them
            const V hy = HW(F_Y), e = Q6_Vh_vpacke_VwVw(chg[1], chg[0]), m = Q6_Vh_vpacke_VwVw(most(Q6_Vub_vabsdiff_VubVub(mean[1], c[1]), rep), most(Q6_Vub_vabsdiff_VubVub(mean[0], c[0]), rep)), ff = VH(255);
            const V p = Q6_Vh_vasl_VhR(Q6_V_vand_VV(e, ff), 7), q = Q6_Vh_vadd_VhVh_sat(Q6_Vh_vasl_VhR(Q6_V_vand_VV(m, ff), 7), VH(131)); V *t = s + 16 * B64;
            Q6_vgather_ARMVh(t, (int)rec, 2047, Q6_V_vand_VV(Q6_Vh_vasr_VhR(q, 4), VH(~1))); V d = Q6_Vh_vmax_VhVh(Q6_Vh_vsub_VhVh(p, q), Q6_V_vzero()); d = Q6_Vh_vmin_VhVh(Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vmin_VhVh(d, q), t[0]), VH(128));  // 0..128
            const V s7 = Q6_Vh_vasl_VhR(d, 7), s2 = Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vasl_VhR(Q6_Vh_vmin_VhVh(d, VH(127)), 8), s7), sm = Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vasl_VhR(s2, 1), Q6_Vh_vsub_VhVh(VH(384), Q6_Vh_vasl_VhR(d, 1)));  // s*s*(3-2s) * 128
            V k = Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vasl_VhR(hy, 7), Q6_Vh_vasl_VhR(Q6_Vh_vmax_VhVh(Q6_Vh_vsub_VhVh(VH(128), sm), Q6_V_vzero()), 1)); k = Q6_Vh_vmin_VhVh(k, VH(128)); const VV KK = four(k); c[0] = lerp7(c[0], mean[0], LO(KK)); c[1] = lerp7(c[1], mean[1], HI(KK));
            // both warps can agree on a wrong place: no darker or brighter than what both pictures show near by
            const V l = luma(c[0], c[1]), z = Q6_Vh_vmin_VhVh(Q6_Vh_vmax_VhVh(l, HW(F_LO)), HW(F_HI)), room = Q6_Vh_vsub_VhVh(luma(mean[0], mean[1]), l), dz = Q6_Vh_vsub_VhVh(z, l), ar = Q6_Vh_vabs_Vh(room);
            Q6_vgather_ARMVh(t + 1, (int)rec, 2047, Q6_V_vand_VV(Q6_Vh_vasr_VhR(ar, 4), VH(~1))); Q ok = Q6_Q_vcmp_gt_VhVh(ar, VH(130)); ok = Q6_Q_vcmp_gtand_QVhVh(ok, Q6_V_vxor_VV(Q6_V_vxor_VV(dz, room), VH(-1)), VH(-32768)); ok = Q6_Q_vcmp_gtand_QVhVh(ok, VH(64), hy);
            const Q same = Q6_Q_vcmp_gt_VhVh(Q6_V_vzero(), Q6_V_vxor_VV(dz, room)); V kz = Q6_Vh_vmin_VhVh(Q6_Vh_vmpy_VhVh_s1_rnd_sat(Q6_Vh_vmin_VhVh(Q6_Vh_vabs_Vh(dz), ar), t[1]), VH(128)); kz = sel(same, Q6_V_vzero(), sel(ok, kz, Q6_V_vzero())); const VV N = four(kz); c[0] = lerp7(c[0], mean[0], LO(N)); c[1] = lerp7(c[1], mean[1], HI(N)); }
        out[2 * i] = Q6_V_vor_VV(c[0], Q6_V_vsplat_R(0xff000000)); out[2 * i + 1] = Q6_V_vor_VV(c[1], Q6_V_vsplat_R(0xff000000)); } }

static void load(int y) { V *da = (V *)(ringA + (y & (RING - 1)) * 8192), *db = (V *)(ringB + (y & (RING - 1)) * 8192); const V *sa = (const V *)(J.a + y * W * 4), *sb = (const V *)(J.b + y * W * 4); for (int i = 0; i < 60; i++) { da[i] = sa[i]; db[i] = sb[i]; } }
#include "motion.h"
static volatile int g_mode, g_both;
static volatile int c_prep[GH + 1], c_draw[GH + 1];
static void work(int id) {
    V *s = scratch + id * (B64 * 16 + 96); const int lock = qurt_hvx_lock ? qurt_hvx_lock(1) : -1; int have = 0; if (g_mode) motion(id, s, g_both); if (id == 0) J.cell = 0; barrier();
    if (g_mode && g_cut) { for (int k; (k = __sync_fetch_and_add(&J.cell, 1)) < 135;) { const V *f = (const V *)(J.a + k * 8 * W * 4); V *t = (V *)(J.o + k * 8 * W * 4); l2(J.a + (k + 1 < 135 ? k + 1 : k) * 8 * W * 4, W * 4, 8, W * 4); for (int i = 0; i < 8 * W * 4 / 128; i++) t[i] = f[i]; }  // the scene changed: nothing between the two, the older picture stays (mid.comp, how.w = 1)
        if (!lock) qurt_hvx_unlock(); barrier(); return; }
    for (int n; (n = __sync_fetch_and_add(&J.cell, 8)) < GH * NF;) for (int i = n; i < n + 8; i++) { const int16_t *f = J.f + i * GW; int16_t *d = cells + i * 192; const V e = Q6_Vh_vsplat_R(f[GW - 1]), a = *(HVX_UVector *)f, b = *(HVX_UVector *)(f + 64), c = *(HVX_UVector *)(f + 96);
        *(V *)(d + 128) = e; *(HVX_UVector *)(d + 1) = a; *(HVX_UVector *)(d + 65) = b; *(HVX_UVector *)(d + 97) = c; d[0] = f[0]; __asm__ volatile("" ::: "memory"); }
    barrier();
    for (int q = 0; q <= GH; q++) {  // the rows between the middles of two rows of cells
        const int y0 = q ? q * CELL - CELL / 2 : 0, y1 = q < GH ? q * CELL + CELL / 2 : H; int need = y1 + MAXV + 3; if (need > H) need = H; const uint64_t t0 = utimer();
        const int nl = (need - have + 1) / 2, ne = q ? NF : 2 * NF;  // reading and the cells in one go, then drawing: two meetings of the threads a row of cells
        for (int k; (k = __sync_fetch_and_add(&c_prep[q], 1)) < nl + ne;) if (k < nl) { const int y = have + 2 * k, e = y + 2 < need ? y + 2 : need; if (e + 12 <= H) { l2(J.a + (y + 12) * W * 4, W * 4, 2, W * 4); l2(J.b + (y + 12) * W * 4, W * 4, 2, W * 4); } for (int i = y; i < e; i++) load(i); }
            else { const int i = k - nl; if (q) expand(q, &rows[(q + 1) & 1], s, i); else expand(i / NF - 1, &rows[i / NF], s, i % NF); }
        have = need; barrier(); const uint64_t t2 = utimer(); const Row *r0 = &rows[q & 1], *r1 = &rows[(q + 1) & 1];
        for (int y; (y = y0 + __sync_fetch_and_add(&c_draw[q], 1)) < y1;) draw(y, r0, r1, s);
        barrier(); if (id == 0) { const uint64_t t3 = utimer(); g_load += t2 - t0; g_draw += t3 - t2; } }
    if (!lock) qurt_hvx_unlock(); }
// Both pictures turned clockwise for a portrait panel: pixel (x, y) goes to (H-1-y, x). Blocks of 32 x 32, rows of OSTR bytes.
#define OSTR (1088 * 4)
static uint8_t *g_rm, *g_rb; static uint64_t g_turn; static uint8_t g_o[W * H * 4] __attribute__((aligned(128)));
static void turn(int x, const uint8_t *src, uint8_t *dst) { V a[32], b[32]; for (int y0 = -8; y0 < H; y0 += 32) { if (y0 + 64 <= H) l2(src + (y0 + 32) * W * 4 + x * 128, 128, 32, W * 4);
    for (int k = 0; k < 32; k++) { int y = y0 + 31 - k; if (y < 0) y = 0; a[k] = *(const V *)(src + y * W * 4 + x * 128); }
    V *p = a, *q = b; for (int r = 0; r < 5; r++) { for (int i = 0; i < 16; i++) { const VV w = Q6_W_vshuff_VVR(p[i + 16], p[i], -4); q[2 * i] = Q6_V_lo_W(w); q[2 * i + 1] = Q6_V_hi_W(w); } V *t = p; p = q; q = t; }
    uint8_t *d = dst + x * 32 * OSTR + (1048 - y0) * 4; for (int i = 0; i < 32; i++) *(V *)(d + i * OSTR) = p[i]; } }
// Pictures mapped once (fastrpc_mmap on the CPU side) and named by their fd: no cache upkeep of 24 MB in every call. What is left is ours:
// the newer picture out of our caches before it is read (the older one was the newer one a call ago), the result written back at the end.
extern int HAP_mmap_get(int, void **, uint64_t *) WEAK; static int g_own; static uint64_t g_cache;
static struct { int fd; void *p; } g_map[40]; static int g_maps;
static void *mapped(int fd) { for (int i = 0; i < g_maps; i++) if (g_map[i].fd == fd) return g_map[i].p; void *v = 0; uint64_t pa; if (!HAP_mmap_get || g_maps == 40 || HAP_mmap_get(fd, &v, &pa) || !v) return 0; g_map[g_maps].fd = fd; g_map[g_maps++].p = v; return v; }
static void clean(const uint8_t *p, int inv) { const uint64_t t0 = utimer(); (void)t0; for (int k; (k = __sync_fetch_and_add(&J.cell, 1)) < 135;) { const uint8_t *q = p + k * 8 * W * 4; if (inv) for (int i = 0; i < 8 * W * 4; i += 64) __asm__ volatile("dccleaninva(%0)" : : "r"(q + i) : "memory"); else for (int i = 0; i < 8 * W * 4; i += 64) __asm__ volatile("dccleana(%0)" : : "r"(q + i) : "memory"); } __asm__ volatile("syncht" : : : "memory"); }
static void entry(void *p) { const int id = (int)p; if (g_own) { const uint64_t t0 = utimer(); clean(J.b, 1); barrier(); if (id == 0) { J.cell = 0; g_cache = utimer() - t0; } barrier(); }
    work(id); if (g_own) { barrier(); const uint64_t t0 = utimer(); if (id == 0) J.cell = 0; barrier(); clean(J.o, 1); barrier(); if (id == 0) g_cache += utimer() - t0; return; } if (!g_rm) return; barrier(); const uint64_t t0 = utimer(); if (id == 0) J.cell = 0; barrier(); const int lock = qurt_hvx_lock ? qurt_hvx_lock(1) : -1;
    for (int n; (n = __sync_fetch_and_add(&J.cell, 1)) < 120;) turn(n % 60, n < 60 ? J.o : J.b, n < 60 ? g_rm : g_rb); if (!lock) qurt_hvx_unlock(); barrier(); if (id == 0) g_turn = utimer() - t0; }

static int g_type;
static int vote(int type, int corner) {
    if (!HAP_power_set) return -99; struct { int type, pad; unsigned char set_en, en; int opt; unsigned char set_lat; unsigned lat; unsigned char set_core; int core[6]; unsigned char set_bus; int bus[6]; unsigned char set_sleep, sleep; int more[16]; } r; memset(&r, 0, sizeof r);
    static int me; r.type = type; r.set_en = 1; r.en = !corner; r.opt = corner ? 0x10 : 1; r.set_lat = 1; r.lat = corner ? 40 : 1000; r.set_core = r.set_bus = 1; for (int i = 0; i < 3; i++) r.core[i] = r.bus[i] = corner; return HAP_power_set(&me, &r); }
static int run(const Args *a, arg_t *p, Stats *st) {
    if (a->threads < 1 || a->threads > NT) return 0x41; const unsigned sz = 6u << 20;
    if (!g_v) { cres at; memset(&at, 0, sizeof at); PK(attr_init)(&at); if (PK(attr_set_serialize)) PK(attr_set_serialize)(&at, 0); PK(attr_set_vtcm_param)(&at, sz, 1); g_ctx = PK(acquire)(&at, 100000); if (g_ctx) g_v = PK(attr_get_vtcm_ptr)(&at); if (!g_v) return 0x42; }
    uint8_t *v = g_v; ringA = v; ringB = v += RINGB; v += RINGB; cells = (int16_t *)v; v += GH * NF * 384; rows = (Row *)v; v += 2 * sizeof(Row); rec = (int16_t *)v; v += 2048; tabs = (V *)v; v += 128 * (2 * B64 + 4); scratch = (V *)v; v += 128 * NT * (B64 * 16 + 96); st->vtcm = v - g_v; if (v - g_v > sz) return 0x43;
    J.a = p[1].buf.pv; J.b = p[2].buf.pv; J.f = g_mode ? g_f : p[3].buf.pv; J.o = p[4].buf.pv; J.flags = a->flags; if (((int)J.a | (int)J.b | (int)J.o) & 127) return 0x44;
    const int units = qurt_hvx_get_units ? qurt_hvx_get_units() : 0; st->units = units; J.t = a->threads; if (units >> 8 && J.t > units >> 8) J.t = units >> 8; st->threads = J.t; g_type = a->vote >> 8; static uint32_t asked; static int asked_rc; if (a->vote && a->vote != asked) { asked = a->vote; asked_rc = vote(a->vote >> 8, a->vote & 255); } st->vote = a->vote ? asked_rc : 1;  // it stays until taken back
    enum { KEEP = (2048 + 128 * (2 * B64 + 4)) / 8 }; static uint64_t keep[KEEP]; static int tables; uint64_t *kp = (uint64_t *)rec; if (tables) for (int i = 0; i < KEEP; i++) kp[i] = keep[i]; else { tables = 1; int16_t *t = (int16_t *)tabs; for (int x = 0; x < W; x++) { const int c = (x + CELL / 2) / CELL, f = (x + CELL / 2) % CELL; t[x] = 2 * c; t[B64 * 64 + x] = (f * 2 + 1) * 32767 / (2 * CELL); }
    int8_t *l = (int8_t *)&tabs[2 * B64]; for (int i = 0; i < 128; i++) l[i] = 0; for (int i = 0; i < 32; i++) { int n = (i + 12) * 100 - 1275; int d = n <= 0 ? 0 : n >= 1785 ? 1024 : n * 1024 / 1785; int s = d * d / 1024 * (3072 - 2 * d) / 1024; l[2 * i] = (int8_t)(127 - s * 127 / 1024); } uint8_t *u = (uint8_t *)&tabs[2 * B64 + 1]; for (int i = 0; i < 128; i++) u[i] = i & 3; int16_t *h = (int16_t *)&tabs[2 * B64 + 2]; for (int i = 0; i < 64; i++) h[i] = i; for (int i = 0; i < 32; i++) ((int *)&tabs[2 * B64 + 3])[i] = i;
    for (int i = 0; i < 1024; i++) { const int r = i < 5 ? 32767 : 262144 / (2 * i + 1); rec[i] = r > 32767 ? 32767 : r; } for (int i = 0; i < KEEP; i++) keep[i] = kp[i]; }  // made once; the steps write over them in the VTCM
    const uint64_t c0 = pcycle(), t0 = utimer();
    J.cell = 0; if (g_mode) { layout(); if (g_used > 2 * RINGB) return 0x46; g_cur ^= 1; memset(g_tm, 0, sizeof g_tm); }
    st->prep = utimer() - t0; g_load = g_draw = g_exp = 0; g_border = 0; for (int i = 0; i <= GH; i++) c_prep[i] = c_draw[i] = 0; b_count = 0; b_gen = 0; __sync_synchronize();
    unsigned short prio = 100; const int pr = qurt_thread_get_priority(qurt_thread_get_id()); if (pr > 0 && pr < 255) prio = pr; unsigned tid[NT]; 
    for (int i = 0; i < J.t; i++) { qattr_t at; memset(&at, 0, sizeof at); at.name[0] = 'd'; at.name[1] = '0' + i; at.prio = prio; at.tt = (unsigned short)-2; at.aff = at.bus = 0xff; at.stack = STACK; at.sp = stacks[i]; const int rc = qurt_thread_create(&tid[i], &at, entry, (void *)i); if (rc) { st->rc = rc; return 0x45; } }
    for (int i = 0; i < J.t; i++) { int s; qurt_thread_join(tid[i], &s); }
    st->cyc = pcycle() - c0; st->ticks = utimer() - t0; st->load = g_load; st->draw = g_draw; st->exp = g_exp; st->border = g_border; return 0; }
static void remember(const float *q) { for (int i = 0; i < CW * CH; i++) for (int k = 0; k < 4; k++) g_hist[(i / CW * 4 + k) * CW + i % CW] = q[i * 4 + k]; q += CW * CH * 4; for (int i = 0; i < GW * GH; i++) for (int k = 0; k < 2; k++) g_vp[(i / GW * 2 + k) * GW + i % GW] = q[i * 4 + k]; }
extern void qurt_timer_sleep(unsigned long long) WEAK;
static void line(volatile void *p) { __asm__ volatile("dccleaninva(%0)\n syncht" : : "r"(p) : "memory"); __asm__ volatile("dccleaninva(%0)\n syncht" : : "r"((char *)p + 64) : "memory"); }
EXPORT int fgdraw_skel_handle_invoke(uint64_t h, uint32_t sc, arg_t *p) {
    switch ((sc >> 24) & 31) { case 0: p[2].h64 = 0x46470002u; return 0; case 1: if (g_ctx) PK(release)(g_ctx); g_ctx = 0; g_v = 0; if (g_type) vote(g_type, 0); return 0;
    case 2: { Args a; memcpy(&a, p[0].buf.pv, sizeof a); Stats st; memset(&st, 0, sizeof st); if (p[1].buf.n < W * H * 4 || p[2].buf.n < W * H * 4 || p[3].buf.n < GW * GH * NF * 2 || p[4].buf.n < W * H * 4) return 0x27; g_mode = 0; const int r = run(&a, p, &st); memcpy(p[5].buf.pv, &st, sizeof st); return r; } }
    if (((sc >> 24) & 31) == 3 || ((sc >> 24) & 31) == 5) { Args a; memcpy(&a, p[0].buf.pv, sizeof a); Stats st; memset(&st, 0, sizeof st); if (p[1].buf.n < W * H * 4 || p[2].buf.n < W * H * 4 || p[4].buf.n < W * H * 4) return 0x27; const float *q = p[3].buf.pv;
        if (a.load) { if (p[3].buf.n < (CW * CH + GW * GH) * 16) return 0x28; remember(q); }
        const int me = (sc >> 24) & 31; if (me == 5 && (p[4].buf.n < 1920 * OSTR || p[6].buf.n < 1920 * OSTR)) return 0x29; g_mode = 1; g_both = a.load; arg_t q5[7]; for (int i = 0; i < 7; i++) q5[i] = p[i]; g_rm = g_rb = 0; if (me == 5) { g_rm = p[4].buf.pv; g_rb = p[6].buf.pv; q5[4].buf.pv = g_o; } const int r = run(&a, q5, &st); g_rm = 0; if (me == 5) { g_tm[7] = g_turn; } memcpy(st.tm, g_tm, sizeof st.tm); st.cut = g_cut; memcpy(p[5].buf.pv, &st, sizeof st);
        if (!r && me == 3 && p[6].buf.n >= 4 * (CW * CH * 4 * 6 + GW * GH * 8)) { float *o = p[6].buf.pv; memcpy(o, g_dbg, sizeof g_dbg); } return r; }
    if (((sc >> 24) & 31) == 6) { struct { Args a; int fd[3]; } q; if (p[0].buf.n < sizeof q) return 0x27; memcpy(&q, p[0].buf.pv, sizeof q); Stats st; memset(&st, 0, sizeof st); arg_t v[7]; memset(v, 0, sizeof v); void *a = mapped(q.fd[0]), *b = mapped(q.fd[1]), *o = mapped(q.fd[2]); if (!HAP_mmap_get) return 0x50; if (!a || !b || !o) return 0x51;
        if (q.a.load) { if (p[1].buf.n < (CW * CH + GW * GH) * 16) return 0x28; remember(p[1].buf.pv); } v[1].buf.pv = a; v[2].buf.pv = b; v[4].buf.pv = o; g_mode = 1; g_both = q.a.load; g_rm = 0; g_own = 1; const int r = run(&q.a, v, &st); g_own = 0; g_tm[7] = g_cache; memcpy(st.tm, g_tm, sizeof st.tm); st.cut = g_cut; memcpy(p[2].buf.pv, &st, sizeof st); return r; }
    if (((sc >> 24) & 31) == 7) { struct { Args a; int fd; } q; if (p[0].buf.n < sizeof q) return 0x27; memcpy(&q, p[0].buf.pv, sizeof q); Ctl *c = mapped(q.fd); if (!c) return 0x51; if (!qurt_timer_sleep) return 0x52; uint32_t seen = 0, naps = 0; Stats st; q.a.load = 0;
        for (;;) { line(c); if (c->stop) return 0; if (c->req == seen) { qurt_timer_sleep(50); naps++; continue; } seen = c->req; arg_t v[7]; memset(v, 0, sizeof v); int r = 0x51; if ((v[1].buf.pv = mapped(c->fd[0])) && (v[2].buf.pv = mapped(c->fd[1])) && (v[4].buf.pv = mapped(c->fd[2]))) { g_mode = 1; g_both = 0; g_rm = 0; g_own = 1; r = run(&q.a, v, &st); g_own = 0; }
            c->rc = r; c->sleeps = naps; __asm__ volatile("syncht" : : : "memory"); c->done = seen; line(&c->done); } }
    return 0x2f; }
