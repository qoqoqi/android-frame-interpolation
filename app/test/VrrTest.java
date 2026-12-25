package local.fg.control;

public class VrrTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void feed(Vrr v, int fps, int times) {
        for (int k = 0; k < times; ++k) v.rate("FPS " + fps + " " + 2 * fps);
    }

    public static void main(String[] args) {
        Vrr v = new Vrr();
        feed(v, 45, Vrr.ENTER - 1);
        check(v.wanted() == 0, "not before five seconds");
        feed(v, 45, 1);
        check(v.wanted() == 90, "45 fps: 90 Hz");
        feed(v, 5, 20);
        v.rate("FPS x y");
        v.rate("STAT rest=0");
        feed(v, 43, 5);
        feed(v, 48, 5);
        check(v.wanted() == 90, "menus, other lines and a little jitter keep it");
        feed(v, 60, Vrr.LEAVE - 1);
        feed(v, 45, 1);
        feed(v, 60, Vrr.LEAVE - 1);
        check(v.wanted() == 90, "two other seconds are not enough");
        feed(v, 60, 1);
        check(v.wanted() == 0, "three end it");
        feed(v, 45, 2 * Vrr.ENTER - 1);
        check(v.wanted() == 0, "the next one has to stay longer");
        feed(v, 45, 1);
        check(v.wanted() == 90, "and then counts");

        for (int fps : new int[]{30, 40, 52, 60, 66, 90, 120}) {
            v = new Vrr();
            feed(v, fps, 100);
            check(v.wanted() == 0, "nothing for " + fps);
        }
        v = new Vrr();
        feed(v, 72, 5);
        check(v.wanted() == 144, "72 fps: 144 Hz");
        v = new Vrr();
        feed(v, 82, 5);
        check(v.wanted() == 165, "82 fps: 165 Hz");

        v = new Vrr();
        for (int k = 0; k < 10; ++k) v.rate("FPS 45 45 rest");
        check(v.wanted() == 0, "a rate at rest does not choose one");
        feed(v, 45, 5);
        for (int k = 0; k < Vrr.LEAVE; ++k) v.rate("FPS 90 90 rest");
        check(v.wanted() == 0, "a game that became fast is let go");

        v = new Vrr();
        for (int k = 0; k < 8; ++k) feed(v, k % 2 == 0 ? 45 : 60, 4);
        check(v.wanted() == 0, "a rate that does not stay is not chosen");
        v.reset();
        feed(v, 45, 5);
        check(v.wanted() == 90, "a new interpolation starts afresh");
        System.out.println("VrrTest ok");
    }
}
