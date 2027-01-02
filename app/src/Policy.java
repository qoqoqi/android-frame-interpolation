package local.fg.control;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** The rules of connecting and registering that need no Android, so that a test on the PC can hold them. */
final class Policy {
    static final long DAY = 24 * 60 * 60 * 1000L;
    /** How long the system keeps a key that has not connected (Settings.Global.DEFAULT_ADB_ALLOWED_CONNECTION_TIME). */
    static final long KEY_DAYS = 7;
    /** Ends within a minute of the start that count as "it keeps ending". */
    static final int SHORT_LIVES = 3;
    /** So many refusals in a row mean the device has forgotten our key; one alone may be a daemon that was just restarting. */
    static final int REFUSALS = 2;

    /** How long to wait before connecting again after the broker ended `shortLives` times in a row right after its start. 0: at once. */
    static long retryDelay(int shortLives) {
        if (shortLives < SHORT_LIVES) return 0;
        return Math.min(2 * 60, 10L << Math.min(shortLives - SHORT_LIVES, 4)) * 60 * 1000L;
    }

    /**
     * When the device drops our key, or 0 for never. The system forgets keys `allowed` ms after their last connection
     * (0: never), and a wireless connection, the only kind we make after the registration, does not count as one
     * (AdbDebuggingManager: MSG_WIFI_DEVICE_CONNECTED does not touch the time). So it runs from the registration.
     */
    static long expires(long registered, long allowed) {
        return registered <= 0 || allowed <= 0 ? 0 : registered + allowed;
    }

    /** Whole days left, rounded up; 0 when it is over. */
    static int daysLeft(long expires, long now) {
        return expires <= now ? 0 : (int) ((expires - now + DAY - 1) / DAY);
    }

    private static final Pattern CODE = Pattern.compile("\\s*(\\d{3})[ -]?(\\d{3})(?:\\D+(\\d{2,5}))?\\s*");

    /**
     * What was typed into the notification: the six digits, and after them, for devices that do not let us hear the
     * pairing dialog, its port ("123456 37123"). {code, port or ""}, or null when it is neither.
     */
    static String[] typed(String s) {
        final Matcher m = CODE.matcher(s == null ? "" : s);
        if (!m.matches()) return null;
        final String port = m.group(3) == null ? "" : m.group(3);
        if (!port.isEmpty() && (Integer.parseInt(port) < 1 || Integer.parseInt(port) > 65535)) return null;
        return new String[]{m.group(1) + m.group(2), port};
    }

    /**
     * Of two lines of /proc/<pid>/stat: whether the first process started before the second. In the same hundredth of a second the
     * lower number counts as the earlier, so that two never both say so. False if either is missing.
     */
    static boolean earlier(String a, String b) {
        final long[] x = started(a), y = started(b);
        return x != null && y != null && (x[0] != y[0] ? x[0] < y[0] : x[1] < y[1]);
    }

    /** {start time, pid}. The name in brackets may hold spaces and brackets itself. */
    private static long[] started(String stat) {
        if (stat == null) return null;
        try {
            return new long[]{Long.parseLong(stat.substring(stat.lastIndexOf(')') + 2).split(" ")[19]), Long.parseLong(stat.substring(0, stat.indexOf(' ')))};
        } catch (RuntimeException e) {
            return null;
        }
    }

    private Policy() {
    }
}
