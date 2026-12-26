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

        // the system lets the screen fall to 60 Hz by itself, which a 60 fps game fills
        p = new Pin();
        feed(p, "FPS 60 60 rest", 5);
        p.screen(60);
        check(!p.wanted(), "one second at 60 Hz is not enough");
        p.screen(144);
        p.screen(60);
        check(!p.wanted(), "in a row");
        p.screen(60);
        check(p.wanted(), "a game that fills a 60 Hz screen asks for it");
        feed(p, "FPS 120 120 rest", 10);
        check(p.wanted(), "not given up again, the screen would only fall anew");
        p.reset();
        feed(p, "FPS 30 60", 1);
        p.screen(60);
        p.screen(60);
        p.screen(0);
        check(!p.wanted(), "a 30 fps game has room at 60 Hz, and nothing is left from before");

        // at 120 Hz after a touch it asks at once, which changes nothing where 120 Hz is the most; then the screen falls
        p = new Pin();
        feed(p, "FPS 60 120", 3);
        p.screen(120);
        check(p.wanted() && !p.fell(), "asked for, not fallen yet");
        feed(p, "FPS 60 60 rest", 2);
        p.screen(60);
        p.screen(60);
        check(p.fell(), "fallen although it was asked for");

        // a screen that takes the rate of the video: 30 fps at 30 Hz has no room, 24 fps at 48 Hz has
        p = new Pin();
        feed(p, "FPS 30 30 rest", 2);
        p.screen(30);
        p.screen(30);
        check(p.fell(), "a 30 fps video fills a 30 Hz screen");
        p = new Pin();
        feed(p, "FPS 24 48", 5);
        p.screen(48);
        p.screen(48);
        check(!p.fell(), "a 24 fps video does not fill a 48 Hz screen");
        check(Pin.fills(43, 60) && !Pin.fills(42, 60) && !Pin.fills(30, 60) && Pin.fills(24, 24) && !Pin.fills(5, 5) && !Pin.fills(120, 120), "where the limit is");

        // kept at 120 Hz, but the device goes back and forth every second: never two seconds in a row
        p = new Pin();
        feed(p, "FPS 60 120", 3);
        for (int k = 0; k < 10; ++k) p.screen(k % 2 == 0 ? 60 : 120);
        check(!p.fell(), "without knowing that it was kept, that is not seen");
        p.kept(120);
        check(!p.fell(), "kept as asked");
        p.kept(60);
        check(p.fell() && p.wanted(), "left once although it was kept");
        check(p.again(), "ask anew");
        p.kept(120);
        check(!p.again(), "back: nothing to ask");
        for (int k = 0; k < 31; ++k) p.kept(60);
        check(!p.again(), "after half a minute less often");
        for (int k = 0; k < 9; ++k) p.kept(60);
        check(p.again(), "but still");
        p = new Pin();
        feed(p, "FPS 60 120", 3);
        check(!p.dropped(120) && !p.fell() && p.dropped(60) && p.fell() && !p.again(), "told of the drop as it happens");
        p = new Pin();
        feed(p, "FPS 24 48", 3);
        check(!p.dropped(50) && !p.fell(), "a drop that leaves room is none");
        p = new Pin();
        feed(p, "FPS 24 48", 3);
        p.kept(50);
        check(!p.fell(), "a 24 fps video at 50 Hz still has room");

        // brought back too often: left alone for a minute, then for two
        p = new Pin();
        long t = 5000;
        for (int k = 0; k < 5; ++k, t += 2000) check(!p.fallen(t) && !p.fallen(t + 300) && !p.tired(t), "five falls, each seen twice");
        feed(p, "FPS 60 60", 3);
        p.kept(60);
        check(p.left() == 1, "seen below");
        check(p.fallen(t) && p.left() == 0 && p.tired(t) && p.tired(t + 59000) && !p.tired(t + 60000), "the sixth in half a minute");
        t += 60000;
        for (int k = 0; k < 5; ++k, t += 1000) check(!p.fallen(t), "counted anew");
        check(p.fallen(t) && p.tired(t + 119000) && !p.tired(t + 120000), "twice as long");
        p.reset();
        check(!p.tired(t), "a new interpolation starts afresh");
        for (int k = 0; k < 40; ++k) check(!p.fallen(t += 7000), "now and then is fine");

        // a 90 fps game never asks
        p = new Pin();
        feed(p, "FPS 90 90", 100);
        check(!p.wanted(), "a fast game never asks");
        System.out.println("PinTest ok");
    }
}
