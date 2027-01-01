s=open('m/out.cpp',encoding='utf8').read()
def r(a,b,n=1):
    global s; assert s.count(a)==n,(s.count(a),a[:80]); s=s.replace(a,b)
r('#include "pace.hpp"','#include "pace.hpp"\n#include <sys/un.h>\n#include <sys/stat.h>\n#include <android/log.h>\n#include "wire.hpp"')
r('struct Shot { int64_t arrive, want, sent; int mid, lead; uint64_t seq; };','struct Shot { int64_t arrive, want, sent; int mid, lead; uint64_t seq; int64_t drawn; }; static int64_t drawnNow;')
r('mid, curLead, mid ? tseq : 0}','mid, curLead, mid ? tseq : 0, drawnNow}')
r('printf("%c %lld %lld %lld %lld %lld %d %lld\\n"','printf("%c %lld %lld %lld %lld %lld %d %lld %lld\\n"')
r('sig[g.s.seq] : 0)); printf("pace','sig[g.s.seq] : 0), (long long)g.s.drawn); printf("pace')
r('static void loop() {','#include "tap.inc"\nstatic void loop() {')
r('while (!stop) { pollfd p{bell, POLLIN, 0}; if (poll(&p, 1, 100) < 1) continue; uint64_t x; read(bell, &x, 8); AImage *im = nullptr, *t; int fd = -1, f;','while (!stop) { AImage *im = nullptr, *t; int fd = -1, f; AHardwareBuffer* b = nullptr; int64_t ta = 0; if (tapped) { if (!tapNext(&b, &ta, &drop)) continue; } else { pollfd p{bell, POLLIN, 0}; if (poll(&p, 1, 100) < 1) continue; uint64_t x; read(bell, &x, 8); }\n    if (!tapped) {')
r('im = t; fd = f; } if (!im) continue;','im = t; fd = f; } if (!im) continue; }')
r('const int64_t tn = nns(); int64_t ta = 0; AImage_getTimestamp(im, &ta); wa.push_back((tn - ta) / 1e6); AHardwareBuffer* b; AImage_getHardwareBuffer(im, &b); Map& m = get(b);','const int64_t tn = nns(); if (im) { AImage_getTimestamp(im, &ta); AImage_getHardwareBuffer(im, &b); } wa.push_back((tn - ta) / 1e6); Map& m = get(b); drawnNow = stamp(m);')
r('q.push_back(im); if (q.size() > 5)','if (im) q.push_back(im); if (q.size() > 5)')
r('if (check && n == 30 && turned) verify(m, get(R[k]));','if (check && n == 60) { dump("a", *last); dump("b", m); dump("m", get(M[k])); }')
r('th = std::thread(loop); return ANativeWindow_toSurface(e, w); }','tapped = getenv("TAP") != nullptr; if (tapped) { vkOpen(); tapOpen(atoi(getenv("TAP"))); } th = std::thread(loop); return ANativeWindow_toSurface(e, w); }')
r('fflush(stdout); }\n#define J','tapSay(); fflush(stdout); }\n#define J')
open('t/out.cpp','w',encoding='utf8').write(s)
j=open('m/Out.java',encoding='utf8').read()
def rj(a,b):
    global j; assert j.count(a)==1,(j.count(a),a[:60]); j=j.replace(a,b)
rj('public static void main(String[] a) throws Throwable { System.load','public static void main(String[] a) throws Throwable { if (a[0].equals("hold")) { Thread.sleep((long) (Double.parseDouble(a[1]) * 1000)); return; } if (android.os.Process.myUid() == 0) { android.system.Os.setgid(2000); android.system.Os.setuid(2000); if (android.system.Os.getuid() != 2000) throw new SecurityException(); } System.load')
rj('tc.getMethod("setDisplaySurface"','SurfaceControl root = null, copy = null; if (System.getenv("TAP") == null) { java.lang.reflect.Constructor<SurfaceControl> mk = SurfaceControl.class.getDeclaredConstructor(); mk.setAccessible(true); copy = mk.newInstance(); Object wm = Class.forName("android.view.WindowManagerGlobal").getMethod("getWindowManagerService").invoke(null); if (!Boolean.TRUE.equals(Class.forName("android.view.IWindowManager").getMethod("mirrorDisplay", int.class, SurfaceControl.class).invoke(wm, 0, copy))) throw new IllegalStateException("mirror refused"); SurfaceControl.Builder rb = new SurfaceControl.Builder().setName("fg_copy"); SurfaceControl.Builder.class.getMethod("setContainerLayer").invoke(rb); SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(rb, "Out"); root = rb.build(); tc.getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(t, root, STACK); t.reparent(copy, root).setVisibility(copy, true).setVisibility(root, true);\n        tc.getMethod("setDisplaySurface"')
rj('invoke(t, d, STACK); t.apply();','invoke(t, d, STACK); t.apply(); }')
rj('close(); t.reparent(sc, null).apply();','close(); t.reparent(sc, null); if (copy != null) t.reparent(copy, null).reparent(root, null); t.apply();')
open('t/Out.java','w',encoding='utf8').write(j)
s=open('t/out.cpp',encoding='utf8').read()
r('#include "tap.inc"','static int64_t margin = 10100000;\n#include "tap.inc"')
r('tapSay(); fflush','printf("margin %.1f ms\\n", margin / 1e6); tapSay(); fflush')
r('int64_t w = ta + pace.lead * V; if (ph) w = ph + int64_t(floor(double(w - ph) / double(V) + .5)) * V;','''int64_t w = ta + pace.lead * V; if (ph) w = ph + int64_t(floor(double(w - ph) / double(V) + .5)) * V;
      // The tap's stamps are the app's own and waver: the first refresh with enough room, and the rhythm of the picture before is kept as long as it has that room
      static int64_t room = 23000000, pw = 0, pt = 0; static std::deque<int64_t> spent; static std::deque<bool> missed; static size_t heard = 0; if (tapped) { std::lock_guard<std::mutex> l(mu); for (; heard < got.size(); heard++) if (got[heard].s.mid) { missed.push_back(!got[heard].at || got[heard].at > got[heard].s.want + V / 2); if (missed.size() > 90) missed.pop_front(); } if (std::count(missed.begin(), missed.end(), true) > 3) { margin += 400000; missed.clear(); } } if (tapped) { spent.push_back(nns() - ta); if (spent.size() > 120) spent.pop_front(); if (spent.size() >= 20) { std::vector<int64_t> z(spent.begin(), spent.end()); std::sort(z.begin(), z.end()); const int64_t need = z[(z.size() - 1) * 90 / 100] + margin; room = need; } } if (tapped && ph) { const int64_t least = ta + room; w = ph + int64_t(ceil(double(least - ph) / double(V))) * V; const int64_t keep = pw + int64_t(floor(double(ta - pt) / double(V) + .5)) * V; static std::deque<int64_t> over; over.push_back(keep - least - V); if (over.size() > 60) over.pop_front(); int64_t sum = 0; for (int64_t z : over) sum += z; const bool earlier = over.size() == 60 && sum > 60 * 250000ll; if (earlier) over.clear(), w = ph + int64_t(floor(double(keep - V - ph) / double(V) + .5)) * V; else if (pw && ta - pt < 100000000 && keep > least - 1000000 && keep < least + V + 2500000) w = ph + int64_t(floor(double(keep - ph) / double(V) + .5)) * V; pw = w; pt = ta; }''')
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
# any rate of the game: the real picture comes half a step of the game after the made one
r('const bool mids = w > lastReal + V / 2;','static std::deque<int64_t> gaps; static int64_t before = 0; if (before && ta - before < 100000000) { gaps.push_back(ta - before); if (gaps.size() > 30) gaps.pop_front(); } before = ta; int64_t half = V; if (gaps.size() >= 8) { std::vector<int64_t> z(gaps.begin(), gaps.end()); std::sort(z.begin(), z.end()); half = std::max<int64_t>(1, (z[z.size() / 2] / 2 + V / 2) / V) * V; } const bool mids = w > lastReal + V / 2;')
r('if (w + V > lastReal + V / 2) { send(turned ? R[k] : b, ta, w + V, 0); lastReal = w + V; }','if (w + half > lastReal + V / 2) { send(turned ? R[k] : b, ta, w + half, 0); lastReal = w + half; }')
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
r('if (check && n == 60) { dump("a", *last); dump("b", m); dump("m", get(M[k])); }','if (check && n >= 40 && n % 25 == 0 && n <= 140) { const std::string i = std::to_string(n / 25); dump(("a" + i).c_str(), *last); dump(("b" + i).c_str(), m); dump(("m" + i).c_str(), get(M[k])); }')
open('t/out.cpp','w',encoding='utf8').write(s)
j=open('t/Out.java',encoding='utf8').read()
rj('throw new SecurityException(); } System.load','throw new SecurityException(); } if (a[0].equals("live")) { Class.forName("Live").getMethod("main", String[].class).invoke(null, (Object) java.util.Arrays.copyOfRange(a, 1, a.length)); return; } System.load')
open('t/Out.java','w',encoding='utf8').write(j)

s=open('t/out.cpp',encoding='utf8').read()
# EARLY with the tap: the picture goes to SurfaceFlinger before the NPU is done; two deadlines then, the hand-over (margin) and the NPU's end (after, before the refresh)
r('const int64_t need = z[(z.size() - 1) * 90 / 100] + margin; room = need; } }','int64_t need = z[(z.size() - 1) * 90 / 100] + margin; if (early && ends.size() >= 20) { std::vector<int64_t> y(ends.begin(), ends.end()); std::sort(y.begin(), y.end()); need = std::max(need, y[(y.size() - 1) * 90 / 100] + after); } else if (early) need = 24000000; room = need; } }')
r('static int64_t margin = 10100000;','static int64_t margin = 10100000, after = int64_t((getenv("AFTER") ? atof(getenv("AFTER")) : 3) * 1e6); static std::deque<int64_t> ends;')
r('if (early) { draw(); last = &m;','if (early) { draw(); last = &m; ends.push_back(nns() - ta); if (ends.size() > 120) ends.pop_front();')
r('printf("margin %.1f ms\\n", margin / 1e6);','printf("margin %.1f ms\\n", margin / 1e6); if (early) { int a = 0, c = 0; for (const Got& g : got) if (g.s.seq && g.s.seq < sig.size() && g.at) { c++; a += g.latch < sig[g.s.seq]; } printf("taken before the NPU was done %d of %d, last room after %.1f\\n", a, c, after / 1e6); }')
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
r('if (!early) { draw(); last = &m; }','if (early && !loaded) { draw(); last = &m; if (work && !ctl) wstart(); continue; } if (!early) { draw(); last = &m; }')  # the first pair brings the tables along, before the worker starts
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
r('true) > 3) { margin += 400000; missed.clear(); }','true) > (early ? 9 : 3)) { if (early && after < 10500000) after = std::min<int64_t>(after + 2500000, 10500000); else margin += 400000; missed.clear(); }')  # refused about 1 in 25 when another window changes in the same commit: a refresh late then. Often: back toward waiting for the NPU
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
r('missed.push_back(!got[heard].at || got[heard].at > got[heard].s.want + V / 2);','{ const Got& g = got[heard]; const bool slow = !g.at || g.at > g.s.want + V / 2; missed.push_back(slow && (!early || (g.s.seq < sig.size() && g.s.want - sig[g.s.seq] > 6000000))); }')  # early: only those done in time and still not taken; a slow NPU is in the measured time already
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
r('printf("margin %.1f ms\\n", margin / 1e6);','{ int lost = 0, all = 0; for (const Got& g : got) all++, lost += !g.at; printf("lost (never on the panel) %d of %d\\n", lost, all); } printf("margin %.1f ms\\n", margin / 1e6);')
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
r('> 6000000))); }','> 6000000))); static int row = 0; if (early && after < 10100000) { row = missed.back() ? row + 1 : 0; if (row >= 3) { after = 10100000; missed.clear(); printf("early hand-over refused three times running: off\\n"); } } }')  # a 60 fps game puts its own picture into the same commit every time
r('if (early && after < 10500000) after = std::min<int64_t>(after + 2500000, 10500000); else margin += 400000;','if (early && after < 10100000) after = std::min<int64_t>(after + 2500000, 10100000); else { margin += 400000; if (early) after += 400000; }')
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
# ahead: the early hand-over is for a game well below the half refresh rate. At 60 of 120 its own picture sits in the same commit, nothing is gained and pictures are lost
r('static std::deque<int64_t> ends;','static std::deque<int64_t> ends; static bool ahead = false;')
r('if (early && !loaded)','const bool nowAhead = ahead; if (early && !loaded)')
r('if (!early) { draw(); last = &m; }','if (!nowAhead) { draw(); last = &m; }')
r('if (early && ends.size() >= 20)','if (nowAhead && ends.size() >= 20)'); r('else if (early) need = 24000000;','else if (nowAhead) need = 24000000;')
r('(!early || (g.s.seq < sig.size() && g.s.want - sig[g.s.seq] > 6000000))','(g.s.seq >= sig.size() || !sig[g.s.seq] || g.s.want - sig[g.s.seq] > 6000000)')
r('if (early && after < 10100000) { row','if (nowAhead && after < 10100000) { row'); r('true) > (early ? 9 : 3)','true) > (nowAhead ? 9 : 3)'); r('if (early && after < 10100000) after =','if (nowAhead && after < 10100000) after ='); r('if (early) after += 400000;','if (nowAhead) after += 400000;')
r('early ? tlFence(tseq) : -1','nowAhead ? tlFence(tseq) : -1'); r('if (early) { draw(); last = &m; ends','if (early && (half > V) != ahead) { ahead = half > V; spent.clear(); ends.clear(); missed.clear(); printf("early hand-over %s\\n", ahead ? "on" : "off"); } if (nowAhead) { draw(); last = &m; ends')
r('g.s.seq < sig.size() && g.at) { c++;','g.s.seq < sig.size() && sig[g.s.seq] && g.at) { c++;')
open('t/out.cpp','w',encoding='utf8').write(s)

s=open('t/out.cpp',encoding='utf8').read()
# refused again and again depends on where in the refreshes the game puts its picture, and that drifts: another try later, each time twice as late
r('if (row >= 3) { after = 10100000;','if (row >= 3) { after = 10100000; offAt = heard; offs++;')
r('static int row = 0;','static int row = 0, offs = 0; static size_t offAt = 0; if (nowAhead && offAt && heard - offAt > (size_t(150) << std::min(offs, 5))) { offAt = 0; after = 3000000; row = 0; printf("early hand-over tried again\\n"); }')
open('t/out.cpp','w',encoding='utf8').write(s)
