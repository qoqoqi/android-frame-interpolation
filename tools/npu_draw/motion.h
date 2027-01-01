// Everything of the engine before the drawing, for HVX: motion/shaders/{look,half,pack,search,median,cut (scene change only),range,pick,
// fixed,mix,near,keep}.comp, 32 cells at a time. Positions are whole numbers in 1/128 pixel, pictures are read by word gathers from VTCM.
typedef float F __attribute__((ext_vector_type(32), aligned(128))); typedef int I __attribute__((ext_vector_type(32), aligned(128)));
enum { LW = 640, LH = 360, LS = 2560, CW = 80, CH = 45, NL = 4 };
static const int lw[NL] = {320, 160, 80, 40}, lh[NL] = {180, 90, 45, 22}, ps[NL] = {1536, 1024, 512, 512}, gwl[NL] = {80, 40, 20, 10}, ghl[NL] = {45, 23, 12, 6};
typedef struct { float *c[4]; int w, h, s; } Fd;  // a field: vector, cost, cost of standing still; s = row in floats
static uint8_t *lk[2], *pk[2][NL]; static int16_t *hl[2][NL]; static uint8_t *b8[2][NL]; static Fd fs[NL], fsb, fmed, fm, fhist, fp[5], fcalm, fseen, fprev, fstill; static I *gt;
static uint8_t g_look[2][LW * LH * 4] __attribute__((aligned(128))); static float g_hist[CW * CH * 4], g_vp[GW * GH * 2]; static int16_t g_f[GW * GH * NF + 64] __attribute__((aligned(128)));
static int g_cur, g_cut; static uint64_t g_tm[8]; static volatile int m_next;

#define FS(x) ((F)Q6_V_vsplat_R(fbits(x)))
#define IS(x) ((I)Q6_V_vsplat_R(x))
INL int fbits(float f) { union { float f; int i; } u; u.f = f; return u.i; }
INL F sf(I m, F a, F b) { return (F)Q6_V_vmux_QVV(Q6_Q_vand_VR((V)m, -1), (V)a, (V)b); }
INL I si(I m, I a, I b) { return (I)Q6_V_vmux_QVV(Q6_Q_vand_VR((V)m, -1), (V)a, (V)b); }
INL I imin(I a, I b) { return (I)Q6_Vw_vmin_VwVw((V)a, (V)b); } INL I imax(I a, I b) { return (I)Q6_Vw_vmax_VwVw((V)a, (V)b); }
INL F fmin_(F a, F b) { return (F)Q6_Vsf_vmin_VsfVsf((V)a, (V)b); } INL F fmax_(F a, F b) { return (F)Q6_Vsf_vmax_VsfVsf((V)a, (V)b); }
INL I lt(F a, F b) { return (I)Q6_V_vand_QR(Q6_Q_vcmp_gt_VsfVsf((V)b, (V)a), -1); } INL I le(F a, F b) { return ~lt(b, a); }
INL I ieq(F a, F b) { return (I)Q6_V_vand_QR(Q6_Q_vcmp_eq_VwVw((V)(a + FS(0)), (V)(b + FS(0))), -1); }
INL int any(I m) { V a = (V)m; for (int k = 64; k >= 4; k >>= 1) a = Q6_V_vor_VV(a, Q6_V_vror_VR(a, k)); return Q6_R_vextract_VR(a, 0); }
INL F tof(I a) { return (F)Q6_Vsf_equals_Vw((V)a); }
INL I toi(F a) { return (I)Q6_Vw_equals_Vsf((V)(a + sf(lt(a, FS(0)), FS(-.5f), FS(.5f)))); }  // to the nearest
INL I flo(F a) { const I t = (I)Q6_Vw_equals_Vsf((V)a); return t + lt(a, tof(t)); }
INL F rsq(F x) { F y = (F)(IS(0x5f3759df) - (I)Q6_Vuw_vlsr_VuwR((V)x, 1)); const F h = x * FS(.5f); y = y * (FS(1.5f) - h * y * y); y = y * (FS(1.5f) - h * y * y); return y * (FS(1.5f) - h * y * y); }
INL F root(F x) { return sf(lt(FS(1e-12f), x), x * rsq(fmax_(x, FS(1e-12f))), FS(0)); }
INL F len(F x, F y) { return root(x * x + y * y); }
INL F rcp(F x) { F y = (F)(IS(0x7ef311c7) - (I)x); y = y * (FS(2) - x * y); y = y * (FS(2) - x * y); return y * (FS(2) - x * y); }
INL F sst(float a, float b, F x) { const F t = fmin_(fmax_((x - FS(a)) * FS(1 / (b - a)), FS(0)), FS(1)); return t * t * (FS(3) - FS(2) * t); }
INL I cl(I a, int hi) { return imin(imax(a, IS(0)), IS(hi)); }
INL I mulc(I a, int c) { return (I)Q6_Vw_vmpyi_VwRh((V)a, c * 65537); }
INL void gw(void *d, const void *base, int bytes, I off) { Q6_vgather_ARMVw((V *)d, (int)base, bytes - 1, (V)off); }
#define AT(f, x, y) ((mulc(y, (f)->s) + (x)) << IS(2))
INL void gf(F *d, const Fd *f, int k, I off) { gw(d, f->c[k], f->s * f->h * 4, off); }

// one place in a picture of four bytes a pixel, read between pixels: four gathers; the same share between pixels for a group of places
typedef struct { const uint8_t *p; int w, h, s; } Im;
typedef struct { I x, y; V xb, xn, yh; } Pt;
INL Pt pt(I x, I y) { Pt r; r.x = x >> IS(7); r.y = y >> IS(7); I a = x & IS(127), b = y & IS(127); a |= a << IS(8); a |= a << IS(16); r.xb = (V)a; r.xn = Q6_Vb_vsub_VbVb(VB(128), (V)a); b |= b << IS(16); r.yh = Q6_Vh_vasl_VhR((V)b, 8); return r; }
INL void tap(V *t, const Im *m, const Pt *p, int ox, int oy) {
    const I x0 = cl(p->x + IS(ox), m->w - 1) << IS(2), x1 = cl(p->x + IS(ox + 1), m->w - 1) << IS(2), y0 = mulc(cl(p->y + IS(oy), m->h - 1), m->s), y1 = mulc(cl(p->y + IS(oy + 1), m->h - 1), m->s); const int n = m->s * m->h;
    gw(t, m->p, n, y0 + x0); gw(t + 1, m->p, n, y0 + x1); gw(t + 2, m->p, n, y1 + x0); gw(t + 3, m->p, n, y1 + x1); }
INL VV mixt(const V *t, const Pt *p) { const VV a = Q6_Wuh_vmpyacc_WuhVubVub(Q6_Wuh_vmpy_VubVub(t[0], p->xn), t[1], p->xb), b = Q6_Wuh_vmpyacc_WuhVubVub(Q6_Wuh_vmpy_VubVub(t[2], p->xn), t[3], p->xb); return Q6_W_vcombine_VV(lerph(HI(a), HI(b), p->yh), lerph(LO(a), LO(b), p->yh)); }  // lo: bytes 0, 2; hi: 1, 3; 32640 = 1
INL V ad(V a, V b) { return Q6_Vuh_vabsdiff_VhVh(a, b); }
#define W4(a, b) ((int)(((b) & 255) * 0x01000100u | ((a) & 255) * 0x00010001u))
INL V dot2(V acc, VV d, int lo, int hi) { return Q6_Vw_vdmpyacc_VwVhRb(Q6_Vw_vdmpyacc_VwVhRb(acc, LO(d), lo), HI(d), hi); }

// ---- pictures to compare ----
static struct { const uint8_t *src; int b; uint8_t *out; } LK;
static void look_load(int i, V *s) { const int y = LK.b + i * 2; for (int k = y; k < y + 2; k++) if (k < H && k >= 0) { if (k + 8 < H && !(k & 1)) l2(LK.src + (k + 8) * W * 4, W * 4, 2, W * 4); V *d = (V *)(ringB + (k & (RING - 1)) * 8192); const V *p = (const V *)(LK.src + k * W * 4); for (int j = 0; j < 60; j++) d[j] = p[j]; } }
static void look_row(int g, V *s) {
    const I id = (I)tabs[2 * B64 + 3]; static const int ox[4] = {0, 1, -4, 5}, oy[4] = {0, 1, 5, -4}; const int fr[4] = {26, 102, 64, 64};
    for (int i = 0; i < LW / 32; i++) { const I x = mulc(id + IS(i * 32), 3); V *t = s; 
        for (int k = 0; k < 4; k++, t += 4) { const I x0 = cl(x + IS(ox[k]), W - 1) << IS(2), x1 = cl(x + IS(ox[k] + 1), W - 1) << IS(2); int y = 3 * g + oy[k], y0 = y < 0 ? 0 : y > H - 1 ? H - 1 : y, y1 = y + 1 < 0 ? 0 : y + 1 > H - 1 ? H - 1 : y + 1; y0 = (y0 & (RING - 1)) * 8192; y1 = (y1 & (RING - 1)) * 8192;
            gw(t, ringB, RINGB, x0 + IS(y0)); gw(t + 1, ringB, RINGB, x1 + IS(y0)); gw(t + 2, ringB, RINGB, x0 + IS(y1)); gw(t + 3, ringB, RINGB, x1 + IS(y1)); }
        V c[4][2]; for (int k = 0; k < 4; k++) { Pt p; p.xb = VB(fr[k]); p.xn = VB(128 - fr[k]); p.yh = VH(fr[k] << 8); const VV m = mixt(s + 4 * k, &p); c[k][0] = LO(m); c[k][1] = HI(m); }
        const V a0 = Q6_Vh_vavg_VhVh_rnd(c[0][0], c[1][0]), a1 = Q6_Vh_vavg_VhVh_rnd(c[0][1], c[1][1]), f0 = Q6_Vh_vavg_VhVh_rnd(c[2][0], c[3][0]), f1 = Q6_Vh_vavg_VhVh_rnd(c[2][1], c[3][1]); const I m = IS(65535);
#define LUM(v0, v1) ((mulc((I)v0 & m, 9798) + mulc((I)v1 & m, 19235) + mulc((I)v0 >> IS(16), 3736)) >> IS(15))
        const I R = (I)a0 & m, B = (I)a0 >> IS(16), G = (I)a1 & m, y = LUM(a0, a1), ar = LUM(f0, f1), h = IS(16384);
        const I o = ((y + IS(64)) >> IS(7)) | (((((B - R) >> IS(2)) + h) >> IS(7)) << IS(8)) | (((((G + G - R - B) >> IS(3)) + h) >> IS(7)) << IS(16)) | (((((y - ar) >> IS(1)) + h) >> IS(7)) << IS(24)); *(V *)(LK.out + g * LS + i * 128) = (V)o; } }
static void copy_look(int g, V *s) { for (int k = 0; k < 2; k++) for (int i = 0; i < 20; i++) ((V *)(lk[k] + g * LS))[i] = ((const V *)(g_look[k ? g_cur : !g_cur] + g * LS))[i]; }

static void halve(const int16_t *a, const int16_t *b, int16_t *d, int n) { for (int i = 0; i < n; i += 64) { const V *p = (const V *)(a + 2 * i), *q = (const V *)(b + 2 * i), u = Q6_Vh_vavg_VhVh(p[0], q[0]), v = Q6_Vh_vavg_VhVh(p[1], q[1]); *(V *)(d + i) = Q6_Vh_vavg_VhVh_rnd(Q6_Vh_vpacke_VwVw(v, u), Q6_Vh_vpacko_VwVw(v, u)); } }
static void bytes(int k, int l, int y) { const int16_t *h = hl[k][l] + y * 384; uint8_t *d = b8[k][l] + y * 512; const int w = lw[l]; for (int i = 0; i < w; i += 128) *(V *)(d + i) = Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_vzero(), Q6_V_vzero(), 7), *(V *)(d + i) = Q6_Vb_vpacke_VhVh(Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(((const V *)(h + i))[1], VH(64)), 7), Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(((const V *)(h + i))[0], VH(64)), 7)); __asm__ volatile("" ::: "memory"); for (int i = w; i < w + 4; i++) d[i] = d[w - 1]; }
static void pyr0(int i, V *s) { const int k = i & 1, y = i >> 1; int16_t t[2][LW] __attribute__((aligned(128)));
    for (int r = 0; r < 2; r++) { const V *p = (const V *)(lk[k] + (2 * y + r) * LS); for (int j = 0; j < 10; j++) ((V *)t[r])[j] = Q6_Vh_vasl_VhR(Q6_V_vand_VV(Q6_Vh_vpacke_VwVw(p[2 * j + 1], p[2 * j]), VH(255)), 7); } halve(t[0], t[1], hl[k][0] + y * 384, 320); bytes(k, 0, y); }
static void pyr1(int i, V *s) { const int k = i & 1, y = i >> 1; halve(hl[k][0] + 2 * y * 384, hl[k][0] + (2 * y + 1) * 384, hl[k][1] + y * 384, 160); bytes(k, 1, y); }
static void pyr2(int i, V *s) { const int k = i & 1, y = i >> 1; halve(hl[k][1] + 2 * y * 384, hl[k][1] + (2 * y + 1) * 384, hl[k][2] + y * 384, 80); bytes(k, 2, y); }
static void pyr3(int i, V *s) { const int k = i & 1, y = i >> 1, p = ((2 * y + 1) * 45 * 128 / 44) - 64, y0 = p >> 7, f = p & 127; int16_t t[80] __attribute__((aligned(128))), *a = hl[k][2] + y0 * 384; for (int x = 0; x < 40; x++) { const int u = a[2 * x] + a[2 * x + 1], v = a[384 + 2 * x] + a[384 + 2 * x + 1]; hl[k][3][y * 384 + x] = (u * (128 - f) + v * f + 128) >> 8; } bytes(k, 3, y); }
static void packs(int i, V *s) {  // rows of all levels, both pictures
    const int k = i & 1; int l = 0, y = i >> 1; while (y >= lh[l]) y -= lh[l++]; const int y3 = y + 3 < lh[l] ? y + 3 : lh[l] - 1, d = l < 3 ? 3 : 0; const uint8_t *a = b8[k][l] + y * 512, *b = b8[k][l] + (l < 3 ? y3 : y) * 512;
    for (int j = 0; j < lw[l]; j += 128) { const VV u = Q6_W_vshuff_VVR(*(HVX_UVector *)(a + j + d), *(V *)(a + j), -1), v = Q6_W_vshuff_VVR(*(HVX_UVector *)(b + j + d), *(V *)(b + j), -1), p = Q6_W_vshuff_VVR(LO(v), LO(u), -2), q = Q6_W_vshuff_VVR(HI(v), HI(u), -2); V *o = (V *)(pk[k][l] + y * ps[l] + j * 4); o[0] = LO(p); o[1] = HI(p); o[2] = LO(q); o[3] = HI(q); } }

// ---- search.comp ----
typedef struct { int l, st; const Fd *in, *out; int same, has, zero, par, steps, hist, over; float lam, lamP, step, adapt; } Sr; static Sr SR;
typedef struct { const Im *A, *B; I cx, cy; F fx, fy; int st, n, w, h; V *t; } Sc;
INL F sraw(const Sc *c, F vx, F vy) {
    const I ux = toi(vx * FS(128)), uy = toi(vy * FS(128)); const Pt a = pt(c->cx - ux, c->cy - uy), b = pt(c->cx + ux, c->cy + uy); V acc = Q6_V_vzero(); const int k1 = c->n == 4 ? 2 * c->st : c->st, m = c->n == 4 ? 2 : 4; V *t = c->t;
    for (int q = 0; q < c->n; q++) { tap(t + 8 * q, c->A, &a, q % m * k1, q / m * k1); tap(t + 8 * q + 4, c->B, &b, q % m * k1, q / m * k1); }
    for (int q = 0; q < c->n; q++) { const VV u = mixt(t + 8 * q, &a), v = mixt(t + 8 * q + 4, &b); acc = dot2(acc, Q6_W_vcombine_VV(ad(HI(u), HI(v)), ad(LO(u), LO(v))), 0x01010101, 0x01010101); }
    const F z = FS(0), ax = c->fx - vx, ay = c->fy - vy, bx = c->fx + vx, by = c->fy + vy, wx = FS(c->w - 1), wy = FS(c->h - 1);
    const F o = fmax_(z - ax, z) + fmax_(ax - wx, z) + fmax_(z - ay, z) + fmax_(ay - wy, z) + fmax_(z - bx, z) + fmax_(bx - wx, z) + fmax_(z - by, z) + fmax_(by - wy, z);
    return tof((I)acc) * FS(1.f / (32640.f * 4 * c->n)) + fmin_(o * FS(.002f), FS(.05f)); }
INL void fbil(const Fd *f, F px, F py, F *x, F *y, V *t) {  // texel position, half a texel taken off
    const I x0 = flo(px), y0 = flo(py); const F u = px - tof(x0), v = py - tof(y0); const I a = cl(x0, f->w - 1), b = cl(x0 + IS(1), f->w - 1), c = cl(y0, f->h - 1), d = cl(y0 + IS(1), f->h - 1); F *g = (F *)t;
    for (int k = 0; k < 2; k++) { gf(g + 4 * k, f, k, AT(f, a, c)); gf(g + 4 * k + 1, f, k, AT(f, b, c)); gf(g + 4 * k + 2, f, k, AT(f, a, d)); gf(g + 4 * k + 3, f, k, AT(f, b, d)); }
    F r[2]; for (int k = 0; k < 2; k++) { const F *q = g + 4 * k, e = q[0] + (q[1] - q[0]) * u, h = q[2] + (q[3] - q[2]) * u; r[k] = e + (h - e) * v; } *x = r[0]; *y = r[1]; }
static __attribute__((noinline)) F sover(const Sc *c, F vx, F vy) {
    const F z = FS(0); const F far = sst(12, 24, FS(2) * len(vx, vy)); if (!any(lt(z, far))) return z; F px, py, qx, qy; const Fd *f = SR.in; const F s = FS(.125f), h = FS(.5f);
    fbil(f, (c->fx - vx) * s - h, (c->fy - vy) * s - h, &px, &py, c->t); fbil(f, (c->fx + vx) * s - h, (c->fy + vy) * s - h, &qx, &qy, c->t); const F two = FS(2);
    const F oth = sst(1, 3, fmin_(len(px * two - vx, py * two - vy), len(qx * two - vx, qy * two - vy))); const I on = lt(z, far) & lt(z, oth); if (!any(on)) return z;
    const I ux = toi(vx * FS(128)), uy = toi(vy * FS(128)); const Pt m = pt(c->cx - ux, c->cy - uy), p = pt(c->cx + ux, c->cy + uy), o = pt(c->cx, c->cy); V *t = c->t, er = Q6_V_vzero(), d = er;
    for (int q = 0; q < 4; q++) { const int x = (q & 1) * 2 * c->st, y = (q >> 1) * 2 * c->st; tap(t, c->A, &m, x, y); tap(t + 4, c->B, &p, x, y); tap(t + 8, c->A, &o, x, y); tap(t + 12, c->B, &o, x, y); tap(t + 16, c->A, &p, x, y); tap(t + 20, c->B, &m, x, y);
        const VV a = mixt(t, &m), b = mixt(t + 4, &p), za = mixt(t + 8, &o), zb = mixt(t + 12, &o), a2 = mixt(t + 16, &p), b2 = mixt(t + 20, &m);
#define ERR(H) Q6_Vh_vmax_VhVh(Q6_Vh_vsub_VhVh_sat(Q6_Vh_vsub_VhVh_sat(Q6_Vh_vmin_VhVh(ad(H(za), Q6_Vh_vavg_VhVh(H(a), H(b))), ad(H(zb), Q6_Vh_vavg_VhVh(H(a), H(b)))), ad(H(za), H(zb))), ad(H(a), H(b))), Q6_V_vzero())
        er = dot2(er, Q6_W_vcombine_VV(ERR(HI), ERR(LO)), 0x01010101, 0x01010101); d = dot2(d, Q6_W_vcombine_VV(ad(HI(a), HI(a2)), ad(LO(a), LO(a2))), 0x01010101, 0x01010101); d = dot2(d, Q6_W_vcombine_VV(ad(HI(b), HI(b2)), ad(LO(b), LO(b2))), 0x01010101, 0x01010101); }
    const F e = tof((I)er) * FS(1 / (16 * 32640.f)), dd = tof((I)d) * FS(.25f / 32640.f); return sf(on & lt(FS(.004f), e), FS(4) * oth * fmax_(e * far - FS(.0625f) * dd, z), z); }
#define STORE(f, k, y, i, v) (*(V *)((f)->c[k] + (y) * (f)->s + (i) * 32) = (V)(v))
static void search_(int n, V *s) {
    const Sr *r = &SR; const int l = r->l, vw = (gwl[l] + 31) / 32, gy = n / vw, gi = n % vw; const I gx = (I)tabs[2 * B64 + 3] + IS(gi * 32); const Im A = {pk[0][l], lw[l], lh[l], ps[l]}, B = {pk[1][l], lw[l], lh[l], ps[l]}; const int o = 4 * 128 / 2 - 64 - 3 * r->st * 64;
    Sc c = {&A, &B, (gx << IS(9)) + IS(o), IS(gy * 512 + o), tof(gx) * FS(4) + FS(2), FS(gy * 4 + 2), r->st, l == 3 ? 16 : 4, lw[l], lh[l], s}; const F z = FS(0), cap = FS(2); const Fd *in = r->in; const float sc = r->same ? 1 : 2;
    F bx = z, by = z; if (r->has) { if (r->same) { bx = *(F *)(in->c[0] + gy * in->s + gi * 32); by = *(F *)(in->c[1] + gy * in->s + gi * 32); } else { fbil(in, tof(gx) * FS(.5f) - FS(.25f), FS(gy * .5f - .25f), &bx, &by, s); bx = bx + bx; by = by + by; } }
    const F r0 = sraw(&c, z, z); F rb = r->has ? sraw(&c, bx, by) : r0, part = FS(1); if (r->adapt > 0) part = FS(1) + FS(-.75f) * fmin_(fmax_(r0 * FS(15) - FS(.5f), z), FS(1)); const F lam = FS(r->lam) * part, lamP = FS(r->lamP) * part;
    F vx = bx, vy = by, best = rb + lam * fmin_(len(bx, by), cap); if (r->zero) { const I m = lt(r0, best); best = sf(m, r0, best); rb = sf(m, r0, rb); vx = sf(m, z, vx); vy = sf(m, z, vy); }
#define TRY(X, Y, MORE, MASK) { const F x_ = X, y_ = Y, r_ = sraw(&c, x_, y_), t_ = r_ + lam * fmin_(len(x_, y_), cap) + (MORE); const I m_ = lt(t_, best) & (MASK); best = sf(m_, t_, best); rb = sf(m_, r_, rb); vx = sf(m_, x_, vx); vy = sf(m_, y_, vy); }
    for (int k = 0; k < r->par; k++) { const I x = cl((gx >> IS(1)) + IS(k < 2 ? 2 * k - 1 : 0), in->w - 1), y = cl(IS((gy >> 1) + (k < 2 ? 0 : 2 * k - 5)), in->h - 1), at = AT(in, x, y); F *t = (F *)s; gf(t, in, 0, at); gf(t + 1, in, 1, at); const F cx = t[0] * FS(sc), cy = t[1] * FS(sc); TRY(cx, cy, lamP, IS(-1)) }
    if (r->hist) { const int e = 1 << l; const I x = cl(((gx * IS(2) + IS(1)) << IS(l)) >> IS(1), CW - 1), y = cl(IS(((gy * 2 + 1) << l) >> 1), CH - 1), at = AT(&fhist, x, y); F *t = (F *)s; for (int k = 0; k < 4; k++) gf(t + k, &fhist, k, at); F h[4]; for (int k = 0; k < 4; k++) h[k] = t[k] * FS(1.f / e); for (int k = 0; k < 2; k++) TRY(h[2 * k], h[2 * k + 1], FS(.005f), IS(-1)) }
    if (r->over) { const I m = ~(ieq(vx, z) & ieq(vy, z)) & lt(r0, best + sover(&c, vx, vy)); best = sf(m, r0, best); rb = sf(m, r0, rb); vx = sf(m, z, vx); vy = sf(m, z, vy); }
    const I go = ~(ieq(vx, z) & ieq(vy, z) & le(best, lamP * FS(r->step / (1 << (r->steps - 1))))); float step = r->step;
    if (any(go)) for (int it = 0; it < r->steps; it++, step *= .5f) { const F x0 = vx, y0 = vy; for (int k = 0; k < 9; k++) if (k != 4) TRY(x0 + FS((k % 3 - 1) * step), y0 + FS((k / 3 - 1) * step), lamP * FS(k & 1 ? step : 1.41421356f * step), go) }
    STORE(r->out, 0, gy, gi, vx); STORE(r->out, 1, gy, gi, vy); STORE(r->out, 2, gy, gi, rb); STORE(r->out, 3, gy, gi, r0); }

static struct { const Fd *in, *out; int jump; } MD;
static void median_(int n, V *s) {
    const Fd *f = MD.in; const int vw = (f->w + 31) / 32, gy = n / vw, gi = n % vw; const I gx = (I)tabs[2 * B64 + 3] + IS(gi * 32);
    for (int c = 0; c < 2; c++) { F *t = (F *)s, v[9], a; for (int k = 0; k < 9; k++) gf(t + k, f, c, AT(f, cl(gx + IS(k % 3 - 1), f->w - 1), cl(IS(gy + k / 3 - 1), f->h - 1))); for (int k = 0; k < 9; k++) v[k] = t[k];
#define S2(p, q) a = v[p]; v[p] = fmin_(a, v[q]); v[q] = fmax_(a, v[q]);
        S2(1, 2) S2(4, 5) S2(7, 8) S2(0, 1) S2(3, 4) S2(6, 7) S2(1, 2) S2(4, 5) S2(7, 8) S2(0, 3) S2(5, 8) S2(4, 7) S2(3, 6) S2(1, 4) S2(2, 5) S2(4, 7) S2(4, 2) S2(6, 4) S2(4, 2) STORE(MD.out, c, gy, gi, v[4]); }
    for (int c = 2; c < 4; c++) STORE(MD.out, c, gy, gi, *(V *)(f->c[c] + gy * f->s + gi * 32)); }

// ---- the finer field ----
static const int ATX[5] = {0, 2, -2, -1, 1}, ATY[5] = {0, 1, -1, 2, -2};
static void range_(int gy, V *s) {  // rows of bytes: lowest and highest of 6x6 pixels in both pictures
    V lo[20], hi[20]; for (int i = 0; i < 20; i++) { lo[i] = Q6_Vb_vsplat_R(-1); hi[i] = Q6_V_vzero(); }
    for (int r = -1; r < 5; r++) { int y = gy * 4 + r; y = y < 0 ? 0 : y > LH - 1 ? LH - 1 : y; const V *a = (const V *)(lk[0] + y * LS), *b = (const V *)(lk[1] + y * LS); for (int i = 0; i < 20; i++) { lo[i] = Q6_Vub_vmin_VubVub(lo[i], Q6_Vub_vmin_VubVub(a[i], b[i])); hi[i] = Q6_Vub_vmax_VubVub(hi[i], Q6_Vub_vmax_VubVub(a[i], b[i])); } }
    int l4[LW / 4 + 1], h4[LW / 4 + 1]; const int *l = (const int *)lo, *h = (const int *)hi; float *ol = fseen.c[2] + gy * fseen.s, *oh = fseen.c[3] + gy * fseen.s;
    for (int x = 0; x < GW; x++) { int mn = 255, mx = 0; for (int k = x ? -1 : 0; k < (x < GW - 1 ? 5 : 4); k++) { const int a = l[4 * x + k] & 255, b = h[4 * x + k] & 255; if (a < mn) mn = a; if (b > mx) mx = b; } ((int *)ol)[x] = mn; ((int *)oh)[x] = mx; }
    __asm__ volatile("" ::: "memory"); for (int i = 0; i < 5; i++) { ((F *)ol)[i] = tof(((I *)ol)[i]) * FS(1 / 255.f); ((F *)oh)[i] = tof(((I *)oh)[i]) * FS(1 / 255.f); } }
typedef struct { I cx, cy; F fx, fy, lo, hi; const Fd *f; int rng; V *t; } Pc; static Im LA, LB;
INL F apart(const Pc *c, F vx, F vy) {  // how far the vectors where its ends lie differ from it, the nearer one
    F *t = (F *)c->t; const Fd *f = c->f; const F q = FS(.25f); const I a = AT(f, cl(flo((c->fx - vx) * q), GW - 1), cl(flo((c->fy - vy) * q), GH - 1)), b = AT(f, cl(flo((c->fx + vx) * q), GW - 1), cl(flo((c->fy + vy) * q), GH - 1)); gf(t, f, 0, a); gf(t + 1, f, 1, a); gf(t + 2, f, 0, b); gf(t + 3, f, 1, b); return fmin_(len(t[0] - vx, t[1] - vy), len(t[2] - vx, t[3] - vy)); }
INL F praw(const Pc *c, F vx, F vy) {
    const I ux = toi(vx * FS(128)), uy = toi(vy * FS(128)); const Pt a = pt(c->cx - ux, c->cy - uy), b = pt(c->cx + ux, c->cy + uy); V *t = c->t, acc = Q6_V_vzero(); V l = acc;
    for (int k = 0; k < 5; k++) { tap(t + 8 * k, &LA, &a, ATX[k], ATY[k]); tap(t + 8 * k + 4, &LB, &b, ATX[k], ATY[k]); }
    for (int k = 0; k < 5; k++) { const VV u = mixt(t + 8 * k, &a), v = mixt(t + 8 * k + 4, &b); acc = dot2(acc, Q6_W_vcombine_VV(ad(HI(u), HI(v)), ad(LO(u), LO(v))), W4(1, 2), W4(2, 2)); l = Q6_Vw_vdmpyacc_VwVhRb(Q6_Vw_vdmpyacc_VwVhRb(l, LO(u), W4(1, 0)), LO(v), W4(1, 0)); }
    F s = tof((I)acc) * FS(1 / 32640.f); if (c->rng) { const F y = tof((I)l) * FS(.1f / 32640.f), out = fmax_(c->lo - y, y - c->hi) - FS(.02f); const I on = lt(FS(0), out); if (any(on)) s = s + sf(on, FS(5) * out * sst(3, 6, apart(c, vx, vy)), FS(0)); } return s * FS(.2f); }
static __attribute__((noinline)) F pover(const Pc *c, F vx, F vy) {
    const F z = FS(0), far = sst(12, 24, len(vx, vy)); if (!any(lt(z, far))) return z; const F oth = sst(3, 6, apart(c, vx, vy)); const I on = lt(z, far) & lt(z, oth); if (!any(on)) return z;
    const I ux = toi(vx * FS(128)), uy = toi(vy * FS(128)); const Pt m = pt(c->cx - ux, c->cy - uy), p = pt(c->cx + ux, c->cy + uy), o = pt(c->cx, c->cy); V *t = c->t, er = Q6_V_vzero(), d = er;
    for (int q = 0; q < 5; q++) { const int x = ATX[q], y = ATY[q]; tap(t, &LA, &m, x, y); tap(t + 4, &LB, &p, x, y); tap(t + 8, &LA, &o, x, y); tap(t + 12, &LB, &o, x, y); tap(t + 16, &LA, &p, x, y); tap(t + 20, &LB, &m, x, y);
        const VV a = mixt(t, &m), b = mixt(t + 4, &p), za = mixt(t + 8, &o), zb = mixt(t + 12, &o), a2 = mixt(t + 16, &p), b2 = mixt(t + 20, &m);
        er = dot2(er, Q6_W_vcombine_VV(ERR(HI), ERR(LO)), W4(1, 2), W4(2, 2)); d = dot2(d, Q6_W_vcombine_VV(ad(HI(a), HI(a2)), ad(LO(a), LO(a2))), W4(1, 2), W4(2, 2)); d = dot2(d, Q6_W_vcombine_VV(ad(HI(b), HI(b2)), ad(LO(b), LO(b2))), W4(1, 2), W4(2, 2)); }
    const F e = tof((I)er) * FS(1 / 32640.f) * far, dd = tof((I)d) * FS(1 / 32640.f); return sf(on & lt(FS(.02f), e), FS(.8f) * oth * fmax_(e - FS(.25f) * dd, z), z); }
#define PSET const int gy = n / 5, gi = n % 5; const I gx = (I)tabs[2 * B64 + 3] + IS(gi * 32); const F z = FS(0); Pc c = {(gx << IS(9)) + IS(192), IS(gy * 512 + 192), tof(gx) * FS(4) + FS(2), FS(gy * 4 + 2), z, z, MD.in, 0, s};
#define LD(f, k) (*(F *)((f)->c[k] + gy * (f)->s + gi * 32))
#define LONG(x, y) (FS(.008f) * still * len(x, y))
static void pick1_(int n, V *s) { PSET F vx, vy; fbil(&fm, tof(gx) * FS(.5f) - FS(.25f), FS(gy * .5f - .25f), &vx, &vy, s); vx = vx + vx; vy = vy + vy; const F qx = LD(&fprev, 0), qy = LD(&fprev, 1); F cost = praw(&c, vx, vy); const F still = praw(&c, z, z), r = praw(&c, qx, qy);
    I m = lt(still, cost + LONG(vx, vy)); cost = sf(m, still, cost); vx = sf(m, z, vx); vy = sf(m, z, vy); F ap = z; for (int k = 0; k < 4; k++) { const I at = AT(&fprev, cl(gx + IS(k < 2 ? 2 * k - 1 : 0), GW - 1), cl(IS(gy + (k < 2 ? 0 : 2 * k - 5)), GH - 1)); F *t = (F *)s; gf(t, &fprev, 0, at); gf(t + 1, &fprev, 1, at); ap = ap + fmin_(len(t[0] - qx, t[1] - qy), FS(16)) * FS(.25f); }
    m = le(ap, FS(.5f)) & lt(r + FS(.001f) + LONG(qx, qy), cost + LONG(vx, vy)); STORE(MD.out, 0, gy, gi, sf(m, qx, vx)); STORE(MD.out, 1, gy, gi, sf(m, qy, vy)); STORE(MD.out, 2, gy, gi, sf(m, r, cost)); STORE(MD.out, 3, gy, gi, still); }
static void pick_(int n, V *s) { PSET const int first = MD.jump == 8, last = MD.jump == 1; c.rng = 1; c.lo = LD(&fseen, 2); c.hi = LD(&fseen, 3); const F mx = LD(MD.in, 0), my = LD(MD.in, 1), still = LD(MD.in, 3), mz = first ? praw(&c, mx, my) : LD(MD.in, 2), own0 = pover(&c, mx, my), lm = LONG(mx, my), full = mz + own0;
    I ok = lt(full, FS(.03f)) & (le(own0, z) | le(full + lm, still)); if (first) ok &= lt(mx * mx + my * my, FS(144)); F ox = mx, oy = my, oz = last ? full : mz;
    if (any(~ok)) { F vx = mx, vy = my, cost = mz, own = mz + lm + own0, best = own; I m = lt(still, best); best = sf(m, still, best); cost = sf(m, still, cost); vx = sf(m, z, vx); vy = sf(m, z, vy);
        for (int k = 0; k < 4; k++) { const I at = AT(MD.in, cl(gx + IS(k == 0 ? MD.jump : k == 1 ? -MD.jump : 0), GW - 1), cl(IS(gy + (k == 2 ? MD.jump : k == 3 ? -MD.jump : 0)), GH - 1)); F *t = (F *)s; gf(t, MD.in, 0, at); gf(t + 1, MD.in, 1, at); const F qx = t[0], qy = t[1]; const I use = ~ok & ~((ieq(qx, vx) & ieq(qy, vy)) | (ieq(qx, mx) & ieq(qy, my))); if (!any(use)) continue;
            const F r = praw(&c, qx, qy), e = r + FS(.002f) + LONG(qx, qy); m = use & lt(e, best); best = sf(m, e, best); cost = sf(m, r, cost); vx = sf(m, qx, vx); vy = sf(m, qy, vy); }
        const I same = ieq(vx, mx) & ieq(vy, my); F more = own0; if (any(~same & ~ok)) { more = sf(same, own0, pover(&c, vx, vy)); m = ~same & lt(fmin_(own, still), best + more); const I keep = lt(own, still); vx = sf(m, sf(keep, mx, z), vx); vy = sf(m, sf(keep, my, z), vy); cost = sf(m, sf(keep, mz, still), cost); more = sf(m, sf(keep, own0, z), more); }
        if (last) cost = cost + more; ox = sf(ok, ox, vx); oy = sf(ok, oy, vy); oz = sf(ok, oz, cost); }
    STORE(MD.out, 0, gy, gi, ox); STORE(MD.out, 1, gy, gi, oy); STORE(MD.out, 2, gy, gi, oz); STORE(MD.out, 3, gy, gi, still); }
static void fixed_(int n, V *s) { PSET F *t = (F *)s, mv = z; const Fd *f = &fp[4]; for (int k = 0; k < 5; k++) { const I at = AT(f, cl(gx + IS(k == 1 ? 2 : k == 2 ? -2 : 0), GW - 1), cl(IS(gy + (k == 3 ? 2 : k == 4 ? -2 : 0)), GH - 1)); gf(t + 2 * k, f, 0, at); gf(t + 2 * k + 1, f, 1, at); } for (int k = 0; k < 5; k++) mv = fmax_(mv, t[2 * k] * t[2 * k] + t[2 * k + 1] * t[2 * k + 1]);
    mv = sst(1, 2.5f, root(mv)); if (!any(lt(z, mv))) { STORE(&fstill, 0, gy, gi, z); return; } I all = IS(0); F stay = z;
    for (int y = -2; y < 6; y += 2) for (int x = -2; x < 6; x += 2) { if ((x + y + 4) & 2) continue; I *q = (I *)s; for (int j = 0; j < 4; j++) { const I at = mulc(cl(IS(gy * 4 + y + (j >> 1)), LH - 1), LS) + (cl((gx << IS(2)) + IS(x + (j & 1)), LW - 1) << IS(2)); gw(q + j, lk[0], LS * LH, at); gw(q + 4 + j, lk[1], LS * LH, at); }
        I a[4], b[4]; for (int j = 0; j < 4; j++) { a[j] = q[j] & IS(255); b[j] = q[4 + j] & IS(255); } const I da[4] = {a[1] - a[0], a[3] - a[2], a[2] - a[0], a[3] - a[1]}, db[4] = {b[1] - b[0], b[3] - b[2], b[2] - b[0], b[3] - b[1]};
        for (int j = 0; j < 4; j++) { const I u = da[j], v = db[j], most = imax((I)Q6_Vw_vabs_Vw((V)u), (I)Q6_Vw_vabs_Vw((V)v)), both = imax(imin(u, v), -imax(u, v)), on = (I)Q6_V_vand_QR(Q6_Q_vcmp_gt_VwVw((V)most, (V)IS(7)), -1); all += most & on; const F fb = tof(both & on); stay = stay + sf(le(tof(most) * FS(.3f), fb), fb, z); } }
    stay = stay * FS(1 / 255.f); STORE(&fstill, 0, gy, gi, sst(.25f, .45f, stay * rcp(tof(all) * FS(1 / 255.f) + FS(1e-4f))) * sst(.2f, .4f, FS(2) * stay) * mv); }
static void last_(int gy, V *s) {  // mix.comp and near.comp, in the form the drawing takes
    int16_t o[NF][192] __attribute__((aligned(128))); I w[NF][6]; const Fd *f = &fp[4], *fx = &fstill; const F z = FS(0), one = FS(1), h = FS(.5f);
    for (int gi = 0; gi < 5; gi++) { const I gx = (I)tabs[2 * B64 + 3] + IS(gi * 32); const F vx = LD(f, 0), vy = LD(f, 1), c = LD(f, 2), st = LD(f, 3), q = FS(.25f), px = tof(gx), py = FS(gy); F sh[2], *t = (F *)s;
        for (int k = 0; k < 2; k++) { const F x = k ? px + vx * q : px - vx * q, y = k ? py + vy * q : py - vy * q; const I x0 = flo(x), y0 = flo(y); const F u = x - tof(x0), v = y - tof(y0); const I a = cl(x0, GW - 1), b = cl(x0 + IS(1), GW - 1), d = cl(y0, GH - 1), e = cl(y0 + IS(1), GH - 1); gf(t, fx, 0, AT(fx, a, d)); gf(t + 1, fx, 0, AT(fx, b, d)); gf(t + 2, fx, 0, AT(fx, a, e)); gf(t + 3, fx, 0, AT(fx, b, e)); const F m = t[0] + (t[1] - t[0]) * u, r = t[2] + (t[3] - t[2]) * u; const F g = one - (m + (r - m) * v); sh[k] = g * g + FS(.01f); }
        F lx = vx, hx = vx, ly = vy, hy = vy; for (int k = 0; k < 9; k++) { const I at = AT(f, cl(gx + IS(k % 3 - 1), GW - 1), cl(IS(gy + k / 3 - 1), GH - 1)); gf(t + 2 * k, f, 0, at); gf(t + 2 * k + 1, f, 1, at); } for (int k = 0; k < 9; k++) { lx = fmin_(lx, t[2 * k]); hx = fmax_(hx, t[2 * k]); ly = fmin_(ly, t[2 * k + 1]); hy = fmax_(hy, t[2 * k + 1]); }
        F lo = LD(&fseen, 2), hi = LD(&fseen, 3), l = len(vx, vy), same = z; const I on = lt(one, l); if (any(on)) { const F lim = one + FS(.15f) * l; static const int8_t ax[8] = {1, -1, 0, 0, 1, -1, 1, -1}, ay[8] = {0, 0, 1, -1, 1, 1, -1, -1};
            for (int k = 0; k < 16; k++) { const int d = k & 8 ? 10 : 4; const I at = AT(f, cl(gx + IS(d * ax[k & 7]), GW - 1), cl(IS(gy + d * ay[k & 7]), GH - 1)); gf(t + 2 * k, f, 0, at); gf(t + 2 * k + 1, f, 1, at); } for (int k = 0; k < 16; k++) same = same + sf(le(len(t[2 * k] - vx, t[2 * k + 1] - vy), lim), one, z); same = sf(on, sst(8, 12.8f, same), z); lo = lo - same; hi = hi + same; }
        const F m128 = FS(128); w[F_VX][gi] = cl(toi(vx * FS(192)) + IS(16000), 32000) - IS(16000); w[F_VY][gi] = cl(toi(vy * FS(192)) + IS(116 * 64), 232 * 64) - IS(116 * 64); w[F_LO][gi] = cl(toi((lo - FS(.05f)) * FS(32640)), 32640); w[F_HI][gi] = cl(toi((hi + FS(.05f)) * FS(32640)), 32640);
        w[F_X][gi] = toi(fmin_(fmax_((c - FS(.4f) * st) * rcp(FS(.4f) * st + FS(.001f)), z), one) * m128); w[F_Y][gi] = toi(LD(fx, 0) * m128); w[F_Z][gi] = toi(sh[0] * rcp(sh[0] + sh[1]) * m128); w[F_W][gi] = lt(FS(6), hx - lx + hy - ly) & IS(13); }
    for (int k = 0; k < NF; k++) { w[k][5] = w[k][4]; V p[3]; for (int i = 0; i < 3; i++) p[i] = Q6_Vh_vpacke_VwVw((V)w[k][2 * i + 1], (V)w[k][2 * i]); int16_t *d = g_f + (gy * NF + k) * GW; *(HVX_UVector *)d = p[0]; *(HVX_UVector *)(d + 64) = p[1]; *(HVX_UVector *)(d + 96) = Q6_V_valign_VVR(p[2], p[1], 64); } }
static void keep_(int n, V *s) { const int vw = 3, gy = n / vw, gi = n % vw; const I gx = (I)tabs[2 * B64 + 3] + IS(gi * 32); const Fd *f = &fm; const F z = FS(0), vx = LD(f, 0), vy = LD(f, 1), h = FS(.5f); F *t = (F *)s, ap = z; const I at = AT(f, cl(flo(tof(gx) + h - vx * h), CW - 1), cl(flo(FS(gy + .5f) - vy * h), CH - 1)); gf(t + 8, f, 0, at); gf(t + 9, f, 1, at);
    for (int k = 0; k < 4; k++) { const I a = AT(f, cl(gx + IS(k < 2 ? 2 * k - 1 : 0), CW - 1), cl(IS(gy + (k < 2 ? 0 : 2 * k - 5)), CH - 1)); gf(t + 2 * k, f, 0, a); gf(t + 2 * k + 1, f, 1, a); } for (int k = 0; k < 4; k++) ap = ap + fmin_(len(t[2 * k] - vx, t[2 * k + 1] - vy), FS(16)) * FS(.25f); const I no = lt(FS(2), ap); const F a = t[8], b = t[9];
    STORE(&fsb, 0, gy, gi, sf(no, z, vx)); STORE(&fsb, 1, gy, gi, sf(no, z, vy)); STORE(&fsb, 2, gy, gi, sf(no, z, a)); STORE(&fsb, 3, gy, gi, sf(no, z, b)); }
static void state_(int n, V *s) { if (n < CH) for (int k = 0; k < 4; k++) memcpy(fhist.c[k] + n * fhist.s, g_hist + (n * 4 + k) * CW, CW * 4); else for (int k = 0; k < 2; k++) memcpy(fprev.c[k] + (n - CH) * fprev.s, g_vp + ((n - CH) * 2 + k) * GW, GW * 4); }
static void save_(int n, V *s) { if (n < CH) for (int k = 0; k < 4; k++) memcpy(g_hist + (n * 4 + k) * CW, fsb.c[k] + n * fsb.s, CW * 4); else for (int k = 0; k < 2; k++) memcpy(g_vp + ((n - CH) * 2 + k) * GW, fp[4].c[k] + (n - CH) * fp[4].s, GW * 4); }

#define PAR(fn, n) { if (!id) m_next = 0; barrier(); for (int i_; (i_ = __sync_fetch_and_add(&m_next, 1)) < (n);) fn(i_, s); barrier(); }
#define ONE(x) { if (!id) { x; } barrier(); }
#define TM(k) if (!id) { const uint64_t n_ = utimer(); g_tm[k] += n_ - tm; tm = n_; }
static float g_dbg[CW * CH * 4 * 6 + GW * GH * 8]; static void dbg(void) { float *o = g_dbg;  const Fd *l[8] = {&fs[3], &fs[2], &fs[1], &fs[0], &fm, &fmed, 0, 0}; for (int i = 0; i < 6; i++, o += CW * CH * 4) for (int y = 0; y < l[i]->h; y++) for (int x = 0; x < l[i]->w; x++) for (int k = 0; k < 4; k++) o[(y * l[i]->w + x) * 4 + k] = l[i]->c[k][y * l[i]->s + x];
    for (int i = 0; i < 2; i++) { const Fd *f = i ? &fp[4] : &fp[0]; for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) for (int k = 0; k < 4; k++) *o++ = f->c[k][y * f->s + x]; } }
static unsigned g_used; static uint8_t *mp; static void *take(int n) { void *r = mp; mp += (n + 127) & ~127; return r; }
static void fd(Fd *f, int w, int h, int n) { f->w = w; f->h = h; f->s = (w + 31) / 32 * 32; for (int k = 0; k < 4; k++) f->c[k] = k < n ? take(f->s * h * 4) : 0; }
static void layout(void) { mp = ringA; for (int k = 0; k < 2; k++) { lk[k] = take(LS * LH); for (int l = 0; l < NL; l++) pk[k][l] = take(ps[l] * lh[l]); }
    for (int l = 0; l < NL; l++) fd(&fs[l], gwl[l], ghl[l], 4); fd(&fsb, CW, CH, 4); fd(&fmed, CW, CH, 4); fd(&fm, CW, CH, 4); fd(&fhist, CW, CH, 4); fd(&fprev, GW, GH, 2);
    uint8_t *m = mp; for (int k = 0; k < 2; k++) for (int l = 0; l < NL; l++) { hl[k][l] = take(768 * lh[l]); b8[k][l] = take(512 * lh[l] + 128); }  // not needed any more when the finer field starts
    uint8_t *e = mp; mp = m; fd(&fp[0], GW, GH, 4); fd(&fp[1], GW, GH, 4); fp[2] = fp[4] = fp[0]; fp[3] = fp[1]; fd(&fcalm, GW, GH, 4); fd(&fseen, GW, GH, 4); fd(&fstill, GW, GH, 1); if (e > mp) mp = e; g_used = mp - ringA; LA = (Im){lk[0], LW, LH, LS}; LB = (Im){lk[1], LW, LH, LS}; }
static void scene(void) { float a = 0, b = 0; for (int y = 0; y < 12; y++) for (int x = 0; x < 20; x++) { const int X = (int)((x + .5f) * (79 / 20.f)), Y = (int)((y + .5f) * (44 / 12.f)); for (int k = 0; k < 4; k++) { const int i = (Y + (k >> 1)) * fm.s + X + (k & 1); a += fm.c[2][i]; b += fm.c[3][i]; } } a *= 1 / 960.f; b *= 1 / 960.f; g_cut = a > .045f && a > .2f * b; }
static __attribute__((noinline)) void motion(int id, V *s, int both) {
    uint64_t tm = utimer(); for (int k = both ? 0 : 1; k < 2; k++) { ONE(LK.src = k ? J.b : J.a; LK.out = g_look[k ? g_cur : !g_cur]) int have = 0; for (int y = 0; y < LH; y += 24) { int need = (y + 24) * 3 + 6; if (need > H) need = H; ONE(LK.b = have) PAR(look_load, (need - have + 1) / 2) have = need; for (int once = 0; once < 1; once++) { if (!id) m_next = y; barrier(); for (int i; (i = __sync_fetch_and_add(&m_next, 1)) < y + 24;) look_row(i, s); barrier(); } } } TM(0)
    PAR(copy_look, LH) PAR(pyr0, 360) PAR(pyr1, 180) PAR(pyr2, 90) PAR(pyr3, 44) PAR(packs, 674) PAR(state_, CH + GH) TM(1)
#define S_(...) { ONE(SR = ((Sr)__VA_ARGS__)) PAR(search_, (gwl[SR.l] + 31) / 32 * ghl[SR.l]) }
    S_({3, 4, 0, &fsb, 0, 0, 0, 0, 2, 1, 0, .002f, .006f, 1, 1}) S_({3, 4, &fsb, &fs[3], 1, 1, 1, 0, 3, 0, 0, .002f, .012f, 4, 1}) S_({2, 4, &fs[3], &fs[2], 0, 1, 1, 4, 2, 1, 0, .002f, .006f, 1, 1}) S_({1, 3, &fs[2], &fs[1], 0, 1, 1, 4, 2, 1, 0, .002f, .006f, 1, 1}) S_({0, 3, &fs[1], &fs[0], 0, 1, 1, 4, 2, 1, 1, .002f, .006f, 1, 1})
#define M_(fn, a, b, j, n) { ONE(MD.in = a; MD.out = b; MD.jump = j) PAR(fn, n) }
    M_(median_, &fs[0], &fmed, 0, 135) S_({0, 3, &fmed, &fm, 1, 1, 0, 0, 2, 0, 0, 0, 0, .5f, 0}) TM(2)
    ONE(scene()) PAR(range_, GH) TM(3) M_(pick1_, &fm, &fp[0], 0, 450) for (int k = 0, j = 8; k < 4; k++, j >>= 1) { if (j == 1) M_(median_, &fp[k], &fcalm, 0, 450) M_(pick_, j == 1 ? &fcalm : &fp[k], &fp[k + 1], j, 450) } TM(4)
    PAR(fixed_, 450) PAR(last_, GH) PAR(keep_, 135) PAR(save_, CH + GH) TM(5) if (J.flags & 4) ONE(dbg()) }
