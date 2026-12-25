package local.fg.control;

public class PinTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void feed(Pin p, String line, int times) {
        for (int k = 0; k < times; ++k) p.rate(line);
    }

    public static void main(String[] args) {
        Pin p = new Pin();
        check(!p.wanted(), "nothing known at first");
        p.rate("FPS 30 60");
        check(!p.wanted(), "one second is not enough");
        p.rate("FPS 30 60");
        check(p.wanted(), "a 30 fps game asks for it");

        // a menu, a still picture or a pause changes nothing
        feed(p, "FPS 5 5", 10);
        feed(p, "FPS 60 60 rest", 10);
        feed(p, "FPS x y", 3);
        feed(p, "STAT rest=0", 3);
        check(p.wanted(), "still pictures and a slow rate at rest say nothing");

        // between the limits: whatever was decided stays
        feed(p, "FPS 70 120", 20);
        check(p.wanted(), "70 fps keeps it");

        // clearly faster for a while ends it, a short burst does not
        feed(p, "FPS 90 90", 2);
        check(p.wanted(), "two fast seconds are not enough");
        p.rate("FPS 60 120");
        feed(p, "FPS 90 90", 2);
        check(p.wanted(), "a slow second starts the count again");
        feed(p, "FPS 90 90", 3);
        check(!p.wanted(), "three fast seconds end it");

        // 60 fps asks for it again
        feed(p, "FPS 60 119", 2);
        check(p.wanted(), "a 60 fps game asks for it");
        p.reset();
        check(!p.wanted(), "a new interpolation starts without it");

        // a 60 fps menu, then a game so fast that the interpolation rests: only rest lines come from then on
        p = new Pin();
        feed(p, "FPS 60 120", 5);
        check(p.wanted(), "the menu asks for it");
        feed(p, "FPS 120 120 rest", 2);
        check(p.wanted(), "two fast seconds at rest are not enough");
        p.rate("FPS 120 120 rest");
        check(!p.wanted(), "a fast game at rest ends it");
        feed(p, "FPS 60 60 rest", 10);
        check(!p.wanted(), "the rate of a 60 Hz screen does not ask for it");

        // a 90 fps game never asks
        p = new Pin();
        feed(p, "FPS 90 90", 100);
        check(!p.wanted(), "a fast game never asks");
        System.out.println("PinTest ok");
    }
}
