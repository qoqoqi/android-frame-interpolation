// The way into the one program for every Hexagon from V73 on. It holds skel.c three times; here the machine is asked which one fits.
#include <stdint.h>
#include "share.h"
#define WEAK __attribute__((weak))
#define HID __attribute__((visibility("hidden")))
typedef union { struct { void *pv; uint32_t n; } buf; uint64_t h64; } arg_t;
typedef int Way(uint64_t, uint32_t, arg_t *);
HID Way fg_1080, fg_1080_small, fg_960;
HID uint8_t fg_upright[1920 * 1080 * 4] __attribute__((aligned(128)));
extern int HAP_compute_res_query_VTCM(unsigned, unsigned *, void *, unsigned *, void *) WEAK;
extern int compute_resource_query_VTCM(unsigned, unsigned *, void *, unsigned *, void *) WEAK;
static Way *way;

// All of the machine's VTCM, in bytes; 0: it does not say.
static unsigned room(void) {
    unsigned all = 0, left = 0, pages[2][36];
    if (HAP_compute_res_query_VTCM) return HAP_compute_res_query_VTCM(0, &all, pages[0], &left, pages[1]) ? 0 : all;
    if (compute_resource_query_VTCM) return compute_resource_query_VTCM(0, &all, pages[0], &left, pages[1]) ? 0 : all;
    return 0;
}

__attribute__((visibility("default"))) int fgdraw_skel_handle_invoke(uint64_t h, uint32_t sc, arg_t *p) {
    const unsigned what = (sc >> 24) & 31;
    if (what == 0) return p[2].h64 = 0x46470002u, 0;
    if (what == 6 || what == 7) {
        if (p[0].buf.n < sizeof(Args)) return 0x27;
        // Not known: the small one, which every machine has room for.
        const int big = room() >= 6u << 20, low = (((const Args *)p[0].buf.pv)->flags & LOW) != 0;
        if (!way) way = !low ? big ? fg_1080 : fg_1080_small : big ? fg_960 : 0;
        if (!way) return 0x48;  // 1280x960 with 4 MB
    }
    return way ? way(h, sc, p) : what == 1 ? 0 : 0x2f;
}
