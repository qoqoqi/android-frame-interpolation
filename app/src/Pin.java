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

    private int slow, fast, low, seen;
    private boolean on, stay;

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
        if (fills(seen, hz)) on = stay = true;
        else screen(hz);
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
        slow = fast = low = seen = 0;
        on = stay = false;
    }
}
