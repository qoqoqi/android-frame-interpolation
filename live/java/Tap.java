package local.fg.control;


import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collection;
import java.util.HashMap;
import java.util.Map;

/**
 * AYN and Retroid: the interpolation gets the game's own pictures from SurfaceFlinger instead of copying the screen (../../root).
 * This is the broker's side: loading it (root/launch/tap.sh, the only part that runs as root), and when to use it. Whatever goes
 * wrong, the game is interpolated the ordinary way, and this is tried again three times at most until another app comes to the front.
 * Main thread of the broker, but for state().
 */
final class Tap {
    private static final String HOME = "/data/local/tmp/fg";
    private static final int TRIES = 3;
    static final int OTHER_SIZE = 5;  // how Live ends when the pictures have another size than its plan
    static final int GONE = 7;        // and when the app was closed

    private boolean wanted;
    /** The app whose own pictures are in use now, or "". */
    volatile String app = "";
    /** The size Live says the pictures have. */
    String seen = "";
    private final Map<String, String> sizes = new HashMap<>();
    private long since, next;
    private int fails;
    // Free size corrections before the normal retry limit: the first ever, and a game opened again shows pictures without the system
    // bars' room first, then full ones. Forgotten after a minute, as the same game opened again is no other app in front.
    private static final int RESIZES = 3;
    private int resized;
    private long resizedAt;

    // ---- loading ----

    /** The user turned it on, which restarts the screen, or off, which does not. `dir`: the files of the engine in use. */
    void turn(boolean on, String dir) {
        ask(on ? "on " + dir : "off", dir);
    }

    /** Another engine may bring another version of it, for the next boot. */
    void sync(String dir) {
        if (new File(HOME, "keep").exists()) ask("sync " + dir, dir);
    }

    private static void ask(String what, String dir) {
        if (Root.there() && !Root.run("setsid sh " + dir + "/tap.txt " + what + " </dev/null >/dev/null 2>&1 &")) System.out.println("low latency: the root service refused");
    }

    /** ready, loading, later, failed: ..., or "" when it is off. */
    String state() {
        final String last = read(new File(HOME, "last"));
        return last.equals("ready") && !(new File(HOME, "keep").exists() && current(read(new File(HOME, "status")), read(new File("/proc/sys/kernel/random/boot_id")))) ? "" : last;
    }

    /** Whether the status SurfaceFlinger wrote is of this boot, with pictures coming. */
    static boolean current(String status, String boot) {
        return !boot.isEmpty() && (" " + status + " ").contains(" boot=" + boot + " ") && (" " + status + " ").contains(" forwarding=1 ");
    }

    private static String read(File f) {
        try {
            return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).trim();
        } catch (java.io.IOException | RuntimeException e) {
            return "";
        }
    }

    // ---- using ----

    /** The user's choice. True if what runs now has to start again for it. */
    boolean wanted(boolean on) {
        final boolean stop = !on && !app.isEmpty();
        if (on && !wanted) fresh();
        wanted = on;
        return stop;
    }

    /** Another app is in front: what went wrong before does not count for it. */
    void fresh() {
        fails = 0;
        next = 0;
        resized = 0;
    }

    boolean due(String front, Collection<String> games, long now) {
        return wanted && fails < TRIES && now >= next && games.contains(front);
    }

    boolean may(String front, Collection<String> games, long now) {
        return due(front, games, now) && state().equals("ready");
    }

    /** Before an interpolation starts: says in its environment whether it is to use this. */
    void start(String front, Collection<String> games, long now, Map<String, String> environment) {
        app = may(front, games, now) ? front : "";
        started(now, environment);
    }

    void started(long now, Map<String, String> environment) {
        since = now;
        seen = "";
        if (app.isEmpty()) return;
        environment.put("FG_TAP", app);
        if (sizes.containsKey(app)) environment.put("FG_TAP_SIZE", sizes.get(app));
    }

    /** It ended by itself, but for a reason of its own (Npu): goes on with the same pictures at once. */
    void notItsFault() {
        app = "";
    }

    /** It ended by itself. Says what comes next, for the log. */
    String ended(int exit, long now) {
        final String was = app;
        app = "";
        if (now - since > 60000) fresh();
        if (exit == GONE) return "the app is gone";  // no failure. A start without a window of it is one (exit 4), so this cannot go round
        if (exit == OTHER_SIZE && seen.matches("[1-9][0-9]{1,4}x[1-9][0-9]{1,4}")) {
            final boolean changed = !seen.equals(sizes.put(was, seen));
            if (now - resizedAt > 60000) resized = 0;
            if (changed && resized < RESIZES) {
                ++resized;
                resizedAt = now;
                return "again with pictures of " + seen;
            }
            // Alternating buffer sizes must also use the failure backoff, even if every new size differs.
        }
        next = now + (20000L << 2 * fails++);
        return fails < TRIES ? "copying the screen for now" : "copying the screen";
    }
}
