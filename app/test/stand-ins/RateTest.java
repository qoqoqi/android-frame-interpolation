package local.fg.control;
import android.view.SurfaceControl;
import android.view.SurfaceControl.*;
public class RateTest {
  static void check(boolean ok, String w) { System.out.println((ok ? "ok   " : "FAIL ") + w); if (!ok) System.exit(1); }
  static Specs sys(int mode, float min, float max) { Specs s = new Specs(); s.defaultMode = mode; s.primaryRefreshRateMin = min; s.primaryRefreshRateMax = max; s.appRequestRefreshRateMin = 0; s.appRequestRefreshRateMax = max; return s; }
  public static void main(String[] a) throws Throwable {
    SurfaceControl.info.supportedDisplayModes = new Mode[]{new Mode(1, 1904, 3040, 60), new Mode(2, 1904, 3040, 90), new Mode(3, 1904, 3040, 120), new Mode(4, 1904, 3040, 144), new Mode(5, 1904, 3040, 165)};
    SurfaceControl.info.activeDisplayModeId = 5;
    SurfaceControl.specs = sys(5, 60, 165);
    Rate r = new Rate();
    r.cool();
    check(r.now() == 165, "165 Hz at first");
    check(r.pin(false), "pin() replaces the wish");
    check(r.now() == 120 && SurfaceControl.specs.primaryRefreshRateMax == 120, "now 120 Hz: " + SurfaceControl.specs);
    check(r.pin(false), "keeps it the next second");
    // the system sends a new wish (a game assistant, an app): taken over again
    SurfaceControl.specs = sys(5, 60, 165); SurfaceControl.info.activeDisplayModeId = 5;
    check(r.pin(false) && r.now() == 120, "pinned again after the system replaced it");
    r.release();
    check(SurfaceControl.specs.equals(sys(5, 60, 165)), "release gives back the wish before: " + SurfaceControl.specs);
    // hot: the system limits to 60; pin() does nothing
    SurfaceControl.specs = sys(1, 60, 60); SurfaceControl.info.activeDisplayModeId = 1;
    check(!r.pin(false) && r.now() == 60, "a heat limit stands");
    // a user who chose 120 or less
    SurfaceControl.specs = sys(3, 60, 120); SurfaceControl.info.activeDisplayModeId = 3;
    check(!r.pin(false) && SurfaceControl.specs.equals(sys(3, 60, 120)), "120 Hz chosen by the user: nothing changes");
    // the same, but the screen was seen at 60 Hz (a video app on a system that goes to 120 Hz only for a touch)
    SurfaceControl.info.activeDisplayModeId = 1;
    check(r.pin(true) && r.now() == 120 && SurfaceControl.specs.primaryRefreshRateMin == 120, "120 Hz allowed but not used: kept there: " + SurfaceControl.specs);
    check(SurfaceControl.specs.appRequestRefreshRateMin == 119.75f && SurfaceControl.specs.appRequestRefreshRateMin <= SurfaceControl.specs.primaryRefreshRateMin, "apps may not ask for less");
    r.release();
    check(SurfaceControl.specs.equals(sys(3, 60, 120)), "and given back: " + SurfaceControl.specs);
    SurfaceControl.specs = sys(1, 60, 60); SurfaceControl.info.activeDisplayModeId = 1;
    check(!r.pin(true) && r.now() == 60, "a limit of 60 Hz still stands");
    // pinned from 144 Hz, then an app in front pulls the screen down: the same pin, closed to apps, and the first wish given back
    SurfaceControl.specs = sys(4, 60, 144); SurfaceControl.info.activeDisplayModeId = 4;
    check(r.pin(false) && SurfaceControl.specs.appRequestRefreshRateMin == 1.25f, "apps may ask for less at first");
    SurfaceControl.info.activeDisplayModeId = 1;
    check(r.pin(true) && r.now() == 120 && SurfaceControl.specs.appRequestRefreshRateMin == 119.75f, "no longer once that left no room");
    Rate after = new Rate(); after.cool(); after.release(); after.cool();
    check(SurfaceControl.specs.defaultMode == 5 && SurfaceControl.specs.appRequestRefreshRateMin == 0, "a new broker knows it as ours");
    SurfaceControl.specs = sys(4, 60, 144); SurfaceControl.info.activeDisplayModeId = 4;
    Rate g = new Rate(); g.cool(); g.pin(false); g.pin(true); g.release();
    check(SurfaceControl.specs.equals(sys(4, 60, 144)), "the first wish comes back: " + SurfaceControl.specs);
    // the same with a limit of the system that is lifted
    SurfaceControl.specs = sys(1, 60, 60); SurfaceControl.info.activeDisplayModeId = 1;
    check(g.hold(false, false) && g.hold(false, true) && r.now() == 120 && SurfaceControl.specs.appRequestRefreshRateMin == 119.5f, "held, closed to apps");
    g.release();
    check(SurfaceControl.specs.equals(sys(1, 60, 60)), "and the limit comes back");
    // no 120 Hz mode
    SurfaceControl.info.supportedDisplayModes = new Mode[]{new Mode(1, 1904, 3040, 60), new Mode(4, 1904, 3040, 144)};
    SurfaceControl.specs = sys(4, 60, 144); SurfaceControl.info.activeDisplayModeId = 4;
    Rate q = new Rate();
    check(!q.pin(false) && SurfaceControl.specs.equals(sys(4, 60, 144)), "no 120 Hz mode: nothing changes");
    // a broker that ended while pinned: the next one gives back the fastest mode, not a 60 Hz limit
    SurfaceControl.info.supportedDisplayModes = new Mode[]{new Mode(1, 1904, 3040, 60), new Mode(3, 1904, 3040, 120), new Mode(5, 1904, 3040, 165)};
    SurfaceControl.specs = sys(5, 60, 165); SurfaceControl.info.activeDisplayModeId = 5;
    Rate first = new Rate();
    first.pin(false);
    Rate next = new Rate();
    next.release();
    check(SurfaceControl.specs.primaryRefreshRateMax == 120, "nothing found yet: find() runs on the first call");
    next.cool();  // one tick of the broker: the takeover happens here
    next.release();
    next.cool();  // the next tick gives it back
    check(SurfaceControl.specs.defaultMode == 5 && SurfaceControl.specs.primaryRefreshRateMax == 165 && SurfaceControl.specs.primaryRefreshRateMin == 0, "taken over: back to 165 Hz, no lower limit: " + SurfaceControl.specs);
    // hold with heat, then cool, then pin: the heat override is released first
    SurfaceControl.specs = sys(5, 60, 165); SurfaceControl.info.activeDisplayModeId = 5;
    Rate h = new Rate(); h.cool();
    SurfaceControl.specs = sys(1, 60, 60); SurfaceControl.info.activeDisplayModeId = 1;  // hot wish
    check(h.hold(true, false), "hold lifts the heat limit");
    SurfaceControl.specs = sys(5, 60, 165); SurfaceControl.info.activeDisplayModeId = 5;  // cool again, system's new wish
    check(h.pin(false) && r.now() >= 0 && SurfaceControl.specs.primaryRefreshRateMax == 120, "pin after the heat: " + SurfaceControl.specs);
    h.release();
    check(SurfaceControl.specs.equals(sys(5, 60, 165)), "and back to the cool wish: " + SurfaceControl.specs);
    // other rates for the game's frame rate (Vrr): changed, left again, and only where the system allows them
    SurfaceControl.info.supportedDisplayModes = new Mode[]{new Mode(1, 1904, 3040, 60), new Mode(2, 1904, 3040, 90), new Mode(3, 1904, 3040, 120), new Mode(4, 1904, 3040, 144)};
    SurfaceControl.specs = sys(4, 60, 144); SurfaceControl.info.activeDisplayModeId = 4;
    Rate v = new Rate(); v.cool();
    check(v.pin(90, false) && v.now() == 90 && v.pin(90, false), "90 Hz for a 45 fps game");
    check(v.pin(144, false) && v.now() == 144, "from there to 144 Hz");
    check(v.pin(false) && v.now() == 120, "and to 120 Hz");
    v.release();
    check(SurfaceControl.specs.equals(sys(4, 60, 144)), "the first wish comes back: " + SurfaceControl.specs);
    check(!v.pin(165, false) && SurfaceControl.specs.equals(sys(4, 60, 144)), "no such mode: nothing changes");
    SurfaceControl.specs = sys(3, 60, 120); SurfaceControl.info.activeDisplayModeId = 3;
    check(!v.pin(144, false), "not above what the system allows");
    check(v.pin(90, false) && v.now() == 90, "below it, yes");
    check(!v.pin(false) && SurfaceControl.specs.equals(sys(3, 60, 120)), "120 Hz was the most anyway: 90 Hz is not left behind: " + SurfaceControl.specs);
    check(v.pin(90, false) && !v.pin(144, false) && SurfaceControl.specs.equals(sys(3, 60, 120)), "nor for a rate that is refused");
    v.release();
    System.out.println("RateTest ok");
  }
}
