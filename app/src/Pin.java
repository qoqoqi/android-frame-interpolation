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

    private int slow, fast;
    private boolean on;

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
        if (in < 15 || f.length > 3 && in < FAST) return;
        if (in <= SLOW) {
            fast = 0;
            if (++slow >= START) on = true;
        } else if (in >= FAST) {
            slow = 0;
            if (++fast >= END) on = false;
        } else {
            slow = fast = 0;  // in between: whatever was decided stays
        }
    }

    boolean wanted() {
        return on;
    }

    /** A new interpolation, or the old one gone: nothing is known about the game. */
    void reset() {
        slow = fast = 0;
        on = false;
    }
}
