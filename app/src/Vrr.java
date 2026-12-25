package local.fg.control;

/**
 * Which screen rate fits the game (an experiment, off by default): twice its frame rate, so that every real and every
 * interpolated picture gets one refresh. A 45 fps game does not fit into 120 Hz (2 and 3 refreshes by turns), a 72 fps one
 * only into 144 Hz. Only rates other than 120 Hz are chosen here; 30 and 60 fps fit that already (Pin). Every change of the
 * screen can be seen, so a rate has to stay for a while, and each time it is left the next one has to stay longer.
 * Fed with the "FPS <in> <out>" lines of the interpolation, once a second.
 */
final class Vrr {
    static final int[] RATES = {90, 144, 165};
    static final int ENTER = 5, LEAVE = 3, WAIT_MAX = 60, SETTLED = 60;  // seconds
    private static final float NEAR = 2, STAY = 3;  // fps off half the rate: to choose it, to keep it

    private int target, candidate, run, away, held, need = ENTER;

    /** Menus and still pictures say nothing. At rest a fast game is seen by its screen rate, which ends a match. */
    void rate(String line) {
        final String[] f = line.split(" ");
        final int in;
        try {
            if (f.length < 3 || !f[0].equals("FPS")) return;
            in = Integer.parseInt(f[1]);
        } catch (NumberFormatException e) {
            return;
        }
        if (in < 15) return;
        final boolean rest = f.length > 3;
        if (target != 0) {
            if (!rest && Math.abs(in - target / 2f) <= STAY) {
                away = 0;
                if (++held >= SETTLED) need = ENTER;
            } else if (++away >= LEAVE) {
                target = candidate = run = away = held = 0;
                need = Math.min(need * 2, WAIT_MAX);
            }
            return;
        }
        int fits = 0;
        if (!rest) for (int r : RATES) if (Math.abs(in - r / 2f) <= NEAR) fits = r;
        if (fits != candidate) {
            candidate = fits;
            run = 0;
        }
        if (fits != 0 && ++run >= need) target = fits;
    }

    /** The screen rate to ask for, 0: none. */
    int wanted() {
        return target;
    }

    void reset() {
        target = candidate = run = away = held = 0;
        need = ENTER;
    }
}
