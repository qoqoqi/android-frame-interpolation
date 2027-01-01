#pragma once
#include <stdint.h>
typedef struct { uint32_t threads, flags, vote, load; } Args;  // flags: 1 borders, 2 rules, 4 copy out the fields; load: take the remembered state from the call, and prepare both pictures
// Shared memory of the waiting worker (method 7): each side writes its own 128 bytes, and both keep them out of their caches.
typedef struct { volatile uint32_t req, stop; int32_t fd[3]; uint32_t pad[27]; volatile uint32_t done; int32_t rc; uint32_t sleeps, pad2[29]; } Ctl;
typedef struct { uint64_t cyc, ticks, load, draw, exp, prep, tm[8]; int32_t rc, threads, units, vote; uint32_t vtcm, border, cut; } Stats;
