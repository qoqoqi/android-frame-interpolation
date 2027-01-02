#pragma once
#include <stdint.h>
typedef struct { uint32_t threads, flags, vote, load; } Args;  // flags: 1 borders, 2 rules, LOW the pictures are 1280x960 and not 1920x1080; load: take the remembered state from the call, and prepare both pictures
// fault: only for tests, 1 = stop answering for 20 s, whatever is asked.
// Shared memory of the waiting worker (method 7): each side writes its own 128 bytes, and both keep them out of their caches.
typedef struct { volatile uint32_t req, stop; int32_t fd[3]; uint32_t fault; volatile uint32_t whole, top; int32_t look; uint32_t both, way, pad[21];  // look: the newer picture made small already (0: not); both: the older one is not the newer one of the call before, prepare it too (whole, top and look then as for a finished picture); way: 0, or 1 or 2 for a result turned for a panel that stands upright: 1088 x 1920, its right 8 columns unused
  volatile uint32_t done; int32_t rc; uint32_t sleeps, pad2[29]; } Ctl;
typedef struct { uint64_t cyc, ticks, load, draw, exp, prep, tm[8]; int32_t rc, threads, units, vote; uint32_t vtcm, border, cut; } Stats;
enum { LOW = 16 };
