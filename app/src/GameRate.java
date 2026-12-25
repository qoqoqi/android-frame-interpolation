package local.fg.control;

/**
 * Asks ColorOS (OPPO, OnePlus, realme) to run the screen at 120 Hz for the app in front, as its own game tools do. That system may
 * draw at 60 Hz whatever range apps are allowed, probably some seconds after the last touch. Only the app being interpolated is asked
 * for, and it is taken back when that ends. When to ask is decided here; Oplus does the asking. No Android here, for GameRateTest.
 */
abstract class GameRate {
    static final int AS_IT_IS = 0, HZ_120 = 3;  // the names that system has for rates
    static final long EVERY = 10000;  // ms: asked again no more often while the screen is at 60 Hz all the same

    private String asked = "";
    private long at;

    /** Whether the system took it. */
    abstract boolean send(String app, int rate) throws Throwable;

    /** Remembers which app is asked for even if this process ends without taking it back ("" for none). */
    abstract void keep(String app);

    /** Once a second. `app`: the one to ask for, or "" for none. `low`: the screen is at 60 Hz or less. True if it has asked just now. */
    boolean want(String app, boolean low, long now) throws Throwable {
        if (!app.equals(asked)) release();
        if (app.isEmpty() || !asked.isEmpty() && !(low && now - at >= EVERY)) return false;
        asked = app;  // before the call: it may have been taken even if the answer fails
        at = now;
        keep(app);
        taken = send(app, HZ_120);
        return true;
    }

    /** The answer to the last request. */
    boolean taken;

    void release() throws Throwable {
        if (asked.isEmpty()) return;
        final String app = asked;
        asked = "";
        send(app, AS_IT_IS);
        keep("");
    }

    /** The one a process before this left behind. */
    void takeOver(String app) throws Throwable {
        asked = app;
        release();
    }
}
