"""Generate a standalone FrameProbe trial from this checkout, leaving app sources untouched."""
from pathlib import Path
import sys


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Live source changed, review trial hook: {old}")
    return text.replace(old, new)


def generate(out):
    root = Path(__file__).resolve().parents[2]
    engine = (root / 'engine/engine.hpp').read_text(encoding='utf-8')
    engine = replace(engine, '"VK_GOOGLE_display_timing", nullptr',
                     '"VK_GOOGLE_display_timing", "VK_KHR_external_fence_fd", "VK_KHR_external_fence", nullptr')
    engine = replace(engine, 'uint32_t nd = 4;', 'uint32_t nd = 6;')
    engine = replace(engine, '    void add(Frame& f, uint32_t idx) {',
                     '    std::function<void(Frame&)> beforeDraw;\n    void add(Frame& f, uint32_t idx) {')
    engine = replace(engine, 'batch.cb.insert(batch.cb.end(), {f.cb, f.render});',
                     'if (beforeDraw && f.timed) beforeDraw(f); else batch.cb.push_back(f.cb);\n'
                     '        batch.cb.push_back(f.render);')

    live = (root / 'live/live.cpp').read_text(encoding='utf-8')
    live = replace(live, '../engine/engine.hpp', 'engine.hpp')
    live = replace(live, '#include "ease.hpp"', '#include "early_trial.h"\n#include "ease.hpp"')
    live = replace(live, 'struct Live : Engine {', 'struct Live : Engine {\n    Trial* test = nullptr;\n    bool trimTrial = false;')
    at = live.index('        VK(vkBeginCommandBuffer(ccb, &bi));', live.index('void take(AImage*'))
    live = live[:at] + """        auto original = ccb;
        if (test && test->variant == 12) {
            test->start(behind[slot ^ 1] != nullptr);
            if (test->ticket) ccb = test->pre[test->ticket->slot];
        }
""" + live[at:]
    live = replace(live, '        pyramid[slot] = false;', """        if (ccb != original) {
            // The first submit now acquires the capture. Consume its fd exactly once.
            const bool acquire = fd >= 0;
            if (acquire) {
                VkImportSemaphoreFdInfoKHR ii{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
                ii.semaphore = drawn;
                ii.flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT;
                ii.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
                ii.fd = fd;
                VK(importFd(dev, &ii));
                fd = -1;
            }
            test->launch(slot, acquire ? drawn : VK_NULL_HANDLE);
            ccb = original;
            VK(vkBeginCommandBuffer(ccb, &bi));
            sync(ccb, true);
        }
        pyramid[slot] = false;""")
    live = replace(live, '    live.initCompare();', """    live.initCompare();
    const int mode = getenv("MODE") ? atoi(getenv("MODE")) : 0;
    if (mode != 0 && mode != 11 && mode != 12) DIE("invalid trial mode");
    if (mode) {
        live.test = new Trial(live, mode);
        live.trimTrial = mode == 12 && !getenv("FG_NO_TRIM30");
        live.beforeDraw = [](Frame& f) {
            auto t = live.test;
            if (t->variant == 11) {
                t->start(true);
                if (t->ticket) {
                    auto cb = t->pre[t->ticket->slot];
                    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                    VK(vkBeginCommandBuffer(cb, &bi));
                    live.sync(cb, true);
                    t->launch(live.cur, VK_NULL_HANDLE);
                }
            }
            t->motionDone(f);
        };
    }""")
    live = replace(live, '    live.run(seconds);',
                   '    live.run(seconds);\n    if (live.test) { live.test->stop(); delete live.test; live.test = nullptr; }')
    live = replace(live, '#include "early_trial.h"', '#include "early_trial.h"\n#include "trim30.h"')
    live = replace(live, '            pairSpan = toReal;', """            pairSpan = toReal;
            if (test && interp && !immediate && gap == 4) {
                const int64_t due = snap(target);
                const int64_t clock = now();
                const bool trim = trimTrial &&
                    trim30(r, gap, pace.lead, slot.mid, slot.real, due, s, lastDue, clock) && next.beat() == 4.0;
                if (trim) target -= r;
                if (trace) std::printf("Z %lld %d %d %d %d %lld %lld %lld %lld %d\\n",
                    (long long)s, gap, pace.lead, slot.mid, slot.real, (long long)(due-s),
                    (long long)(due-lastDue), (long long)(clock-s), (long long)tilt, int(trim));
            }""")
    live = replace(live, '    live.run(seconds);', '    live.run(seconds); std::fflush(stdout);')

    out.mkdir(parents=True, exist_ok=False)
    (out / 'engine.hpp').write_text(engine, encoding='utf-8')
    (out / 'live.cpp').write_text(live, encoding='utf-8')


if __name__ == '__main__':
    generate(Path(sys.argv[1]))
