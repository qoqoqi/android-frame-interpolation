package local.fg.control;

/**
 * Whether the screen should be kept at 120 Hz while the interpolation runs. A 60 fps output does not fit into 144 or 165 Hz:
 * at 165 Hz the frames take 2 and 3 refreshes by turns (12 and 18 ms), which shows as judder that no pacing can take away.
 * 120 Hz holds 60 and 120 fps evenly. A game that runs faster than 60 fps is better off at the panel's own rate, so the
 * pin is only asked for while the game is seen at 60 fps or less, and given up once it is clearly faster for a while.
 * Fed with the "FPS <in> <out>" lines of the interpolation (see Session.rate()), once a second.
 */
final class Pin {
    static final int SLOW = 62, FAST = 75;  // in fps: at most this asks for the pin, at least this for a while ends it
    static final int START = 2, END = 3;     // seconds in a row

    private int slow, fast, low, seen, left;
    private boolean on, stay;

    static final int FALLS = 6, WITHIN = 30000, PAUSE = 60000;  // that many falls in that time (ms) end it for a minute, then two, up to eight
    private final long[] falls = new long[FALLS];
    private int fall;
    private long lastFall, until, pause;

    /**
     * The screen fell although it was kept, at this time (ms). Brought back each time, a screen that falls every second or two would
     * go up and down all the while, which looks worse than one that stays at 60 Hz. True if that is now left alone for a while.
     */
    boolean fallen(long t) {
        if (tired(t) || lastFall != 0 && t - lastFall < 1000) return false;  // one fall may be seen twice
        final long first = falls[fall];  // the oldest of the last FALLS - 1 and this one
        falls[fall] = lastFall = t;
        fall = (fall + 1) % (FALLS - 1);
        if (first == 0 || t - first > WITHIN) return false;
        java.util.Arrays.fill(falls, 0);
        pause = pause == 0 ? PAUSE : Math.min(2 * pause, 8 * PAUSE);
        until = t + pause;
        left = 0;
        return true;
    }

    /** Whether the screen is left alone for now, as it fell too often. */
    boolean tired(long t) {
        return t < until;
    }

    /**
     * One "FPS" line. Menus and still pictures say nothing. While the picture goes through as it is (" rest") only a fast game
     * counts: pinned at 120 Hz, a game above about 86 fps is never seen in any other way. A slow rate at rest is the screen's own.
     */
    void rate(String line) {
        final String[] f = line.split(" ");
        final int in;
        try {
            if (f.length < 3 || !f[0].equals("FPS")) return;
            in = Integer.parseInt(f[1]);
        } catch (NumberFormatException e) {
            return;
        }
        seen = in;
        if (in < 15 || f.length > 3 && in < FAST) return;
        if (in <= SLOW) {
            fast = 0;
            if (++slow >= START) on = true;
        } else if (in >= FAST) {
            slow = 0;
            if (++fast >= END && !stay) on = false;
        } else {
            slow = fast = 0;  // in between: whatever was decided stays
        }
    }

    /**
     * The rate the screen runs at, once a second while it is not hot. Some systems let it fall to 60 Hz after a few seconds although
     * they allow more (a Lenovo TB324ZC with every app it does not know). A game of 60 fps then fills it and gets no frames in
     * between, and a faster one is held back. So 120 Hz is asked for then, too, and not given up again: it would only fall anew.
     */
    void screen(float hz) {
        low = !stay && fills(seen, hz) ? low + 1 : 0;  // also after rate() asked: where only 120 Hz is allowed, that alone changes nothing
        if (low >= START) on = stay = true;
    }

    /**
     * The same for a screen that was already kept at 120 Hz a second ago. Seen below that even once, the device left it for what an
     * app asked for. Some go back and forth every other second (an OPPO OPD2515), which never makes START seconds in a row.
     */
    void kept(float hz) {
        left = fills(seen, hz) ? left + 1 : 0;
        if (left > 0) on = stay = true;
        else screen(hz);
    }

    /** The same, told the moment the rate changed. True if 120 Hz should be asked for at once. */
    boolean dropped(float hz) {
        if (!fills(seen, hz)) return false;
        on = stay = true;
        return true;
    }

    /**
     * Whether to ask for 120 Hz anew: the screen left it with the range for apps closed, too. That OPPO does, but came back to 120 Hz
     * each time the range was set. Usually dropped() was there before. Every second for half a minute, then every ten, should that do nothing.
     */
    boolean again() {
        return left > 0 && (left <= 30 || left % 10 == 0);
    }

    /** Seconds in a row it was seen below although it was kept. */
    int left() {
        return left;
    }

    boolean wanted() {
        return on;
    }

    /**
     * Whether pictures at this rate leave a screen of 60 Hz or less no room for one in between. Not only 60 fps at 60 Hz: some
     * devices run the screen at the rate of the video, 30 Hz for one of 30 fps (and 48 Hz for 24 fps, which leaves room).
     */
    static boolean fills(int fps, float hz) {
        return hz > 0 && hz < 61 && fps >= 15 && fps > 0.7f * hz;
    }

    /** Whether it was seen at 60 Hz or less with a game that filled it. */
    boolean fell() {
        return stay;
    }

    /** A new interpolation, or the old one gone: nothing is known about the game. */
    void reset() {
        slow = fast = low = seen = left = fall = 0;
        lastFall = until = pause = 0;
        java.util.Arrays.fill(falls, 0);
        on = stay = false;
    }
}
