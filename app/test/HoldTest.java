package local.fg.control;

public class HoldTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    public static void main(String[] args) {
        // A video player asked for 60 Hz on a screen that may run at 120: that is to be overruled.
        check(Hold.appLowered(120, 60, 0, 120));
        // Android 14 and later: the panel may stay at 120 while the system draws at 60 for the app; now() gives the lower one.
        // A limit of the system (heat, a game it limits, a user who chose 60 Hz) is not an app's wish: the other path.
        check(!Hold.appLowered(60, 60, 0, 120));
        // Already at the rate, or nothing known: nothing to do.
        check(!Hold.appLowered(120, 120, 0, 120));
        check(!Hold.appLowered(120, 0, 0, 120));
        // Apps may not ask for less any more (ours is set, or the system keeps them up): nothing to overrule.
        check(!Hold.appLowered(120, 60, Hold.appMark(120), 120));
        check(!Hold.appLowered(144, 60, 120, 120));
        // 144 Hz allowed, 120 kept: an app at 60 still counts.
        check(Hold.appLowered(144, 60, 0, 120));

        // What we set is told apart from what the system sets: from the old MARK (1.5), from 0, and from any whole rate.
        final float[] modes = {60, 90, 120, 144};
        check(Hold.appMark(120) < 120 && Hold.appMark(120) > 119);
        for (float m : modes) check(Hold.isAppMark(Hold.appMark(m), modes));
        for (float least : new float[]{0, 1.5f, 30, 60, 90, 120, 144, 119.5f}) check(!Hold.isAppMark(least, modes));
        check(!Hold.isAppMark(Hold.appMark(165), modes));  // a mode this screen does not have
        // An app asking for the kept rate itself is still inside the range.
        check(120 >= Hold.appMark(120));
        System.out.println("hold against an app's 60 Hz ok");
    }
}
