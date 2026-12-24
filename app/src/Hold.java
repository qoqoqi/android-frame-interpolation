package local.fg.control;

/**
 * The parts of Rate's decisions that need no Android, so that tools/test.sh can check them.
 *
 * Besides a limit the system sets (heat, a game it limits), an app can take the screen down: a video player asks for 60 Hz
 * to play a 60 fps video. The allowed range then still reaches 120 Hz, but SurfaceFlinger follows the app's wish, and at
 * 60 Hz a 60 fps picture fills every refresh: the interpolation rests. Against that Rate raises the lowest rate apps may ask
 * for to just below the mode it keeps, and the lowest rate of the primary range with it: up to Android 13 SurfaceFlinger refuses
 * specs whose app range does not contain the primary range (isPolicyValidLocked), later ones only log an error.
 */
final class Hold {
    private Hold() {}

    // How far below the kept mode the lowest app rate goes. Below the mode, so that the mode itself still counts as an app's
    // wish; a quarter, which no system limit uses, so that a broker that starts while one is set can tell it is ours.
    static final float BELOW = 0.25f;

    /** The lowest rate apps may ask for while `mode` (Hz) is kept against an app's wish. */
    static float appMark(float mode) {
        return mode - BELOW;
    }

    /** Whether `least`, the lowest rate apps may ask for, is one that appMark() gave for one of these modes. */
    static boolean isAppMark(float least, float[] modes) {
        for (float m : modes) if (Math.abs(least - appMark(m)) < 0.01f) return true;
        return false;
    }

    /** The lowest rate of the primary range while the app mark is `least`. One the system keeps higher stays. */
    static float primary(float was, float least) {
        return Math.max(was, least);
    }

    /** The same after a broker that ended while it kept the rate: ours goes, one the system had set stays. */
    static float primaryAfter(float is, float[] modes) {
        return isAppMark(is, modes) ? 0 : is;
    }

    /**
     * Whether the screen runs below `best` only because an app asked for it: the system allows `best` (`top`, the highest
     * rate allowed), the screen runs at `now`, and apps may still ask for less (`least`).
     */
    static boolean appLowered(float top, float now, float least, float best) {
        return top > best - 1 && now > 0 && now < best - 1 && least < best - 1;
    }
}
