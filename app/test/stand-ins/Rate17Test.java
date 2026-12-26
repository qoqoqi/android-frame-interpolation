package local.fg.control;
import android.view.SurfaceControl;
import android.view.SurfaceControl.*;
/** Rate.java against the shape these classes have in Android 17: ranges, and one call that sets several displays. */
public class Rate17Test {
  static void check(boolean ok, String w) { System.out.println((ok ? "ok   " : "FAIL ") + w); if (!ok) System.exit(1); }
  static void sys(int mode, float max) { Specs s = new Specs(); s.displayToken = SurfaceControl.token; s.defaultMode = mode; for (Ranges r : new Ranges[]{s.primaryRanges, s.appRequestRanges}) r.physical.max = r.render.max = max; SurfaceControl.specs = s; SurfaceControl.info.activeDisplayModeId = mode; }
  public static void main(String[] a) throws Throwable {
    SurfaceControl.info.supportedDisplayModes = new Mode[]{new Mode(1, 60), new Mode(2, 90), new Mode(3, 120), new Mode(4, 144)};
    sys(4, 144);
    Rate r = new Rate();
    r.cool();
    check(r.pin(false, false) && r.now() == 120, "144 Hz: kept at 120 Hz: " + SurfaceControl.specs);
    check(SurfaceControl.applied != null && SurfaceControl.applied != SurfaceControl.token, "the mark is a new one, not the display");
    check(r.pin(false, false), "keeps it the next second");
    r.release();
    check(SurfaceControl.specs.defaultMode == 4 && SurfaceControl.specs.primaryRanges.physical.max == 144, "given back: " + SurfaceControl.specs);
    sys(3, 120);
    SurfaceControl.info.activeDisplayModeId = 1;
    check(!r.pin(false, false) && r.pin(true, false) && r.now() == 120, "120 Hz allowed, 60 Hz used: brought back to 120 Hz");
    check(SurfaceControl.specs.appRequestRanges.physical.min == 119.75f && SurfaceControl.specs.appRequestRanges.render.min == 119.75f, "closed to apps");
    r.release();
    r.cool();
    sys(1, 60);
    check(!r.pin(true, false) && r.hold(true, false) && r.now() == 120, "a limit of 60 Hz: only hold() lifts it");
    r.release();
    check(SurfaceControl.specs.defaultMode == 1 && r.now() == 60, "and gives it back");
    System.out.println("Rate17Test ok");
  }
}
